package store

import (
	"context"
	"crypto/rand"
	"database/sql"
	"encoding/base32"
	"errors"
	"strings"
	"time"

	"ttt2-server/internal/glicko"
)

// Match results and ratings. A match's winner, fighters and stage are what both games said (MATCH_RESULT:
// internal/hub/results.go decides when they agree). A match with a winner is rated once, on its board:
//
//   - BoardRanked: a ranked match whose ranked results the two games agreed on;
//   - BoardLounge: a Fighting Lounge cabinet match (a Player Match both games called a cabinet match).
//
// Ratings are Glicko-2, one game at a time (internal/glicko). The public pages name a player by a random id made
// when their first result is kept - never by Steam ID.

// Rating boards.
const (
	BoardRanked = "ranked"
	BoardLounge = "lounge"
)

// `rated` of a match.
const (
	ratedNotYet = 0
	ratedDone   = 1
	ratedNever  = 2
)

// rateWait: how long a match without what rating needs (a winner, its ranked result) is looked at again before it
// is given up - a ranked result settles at most 30 minutes after the match.
const rateWait = 40 * time.Minute

// MaxFighters: the fighters of one PC in a match (a tag team; pair play has one each).
const MaxFighters = 2

// MatchSide is one PC's part of a match's result.
type MatchSide struct {
	SteamID  uint64
	Won      bool
	Rounds   int   // rounds won; -1 not known
	Fighters []int // character ids, at most MaxFighters
}

// SetMatchResult keeps a match's result: its stage (-1 not known), whether it was a lounge cabinet match, and each
// PC's side. Players that are not in the match are ignored.
func (s *Store) SetMatchResult(match int64, stage int, lounge bool, sides []MatchSide) error {
	ctx, cancel := context.WithTimeout(context.Background(), 10*time.Second)
	defer cancel()
	tx, err := s.db.BeginTx(ctx, nil)
	if err != nil {
		return err
	}
	defer tx.Rollback()
	var st any
	if stage >= 0 {
		st = stage
	}
	if _, err := tx.ExecContext(ctx, `UPDATE matches SET stage = ?, lounge = ? WHERE id = ?`, st, lounge, match); err != nil {
		return err
	}
	for _, side := range sides {
		var rounds any
		if side.Rounds >= 0 {
			rounds = side.Rounds
		}
		r, err := tx.ExecContext(ctx, `UPDATE match_players SET won = ?, rounds = ? WHERE match_id = ? AND steam_id = ?`,
			side.Won, rounds, match, int64(side.SteamID))
		if err != nil {
			return err
		}
		if n, _ := r.RowsAffected(); n == 0 {
			continue
		}
		if _, err := tx.ExecContext(ctx, `DELETE FROM match_chars WHERE match_id = ? AND steam_id = ?`, match, int64(side.SteamID)); err != nil {
			return err
		}
		for slot, c := range side.Fighters {
			if slot >= MaxFighters {
				break
			}
			if _, err := tx.ExecContext(ctx, `INSERT INTO match_chars (match_id, steam_id, slot, char_id) VALUES (?, ?, ?, ?)`,
				match, int64(side.SteamID), slot, c); err != nil {
				return err
			}
		}
		if err := ensurePublicID(ctx, tx, side.SteamID); err != nil {
			return err
		}
	}
	return tx.Commit()
}

// ensurePublicID gives a player the id the public pages name them by, once.
func ensurePublicID(ctx context.Context, tx *sql.Tx, steamID uint64) error {
	var have int
	err := tx.QueryRowContext(ctx, `SELECT 1 FROM public_ids WHERE steam_id = ?`, int64(steamID)).Scan(&have)
	if err == nil || !errors.Is(err, sql.ErrNoRows) {
		return err
	}
	for try := 0; ; try++ {
		var b [8]byte
		if _, err := rand.Read(b[:]); err != nil {
			return err
		}
		pid := strings.ToLower(base32.StdEncoding.WithPadding(base32.NoPadding).EncodeToString(b[:]))
		if _, err = tx.ExecContext(ctx, `INSERT INTO public_ids (steam_id, pid) VALUES (?, ?)`, int64(steamID), pid); err == nil || try >= 3 {
			return err
		}
	}
}

// RateMatches rates the ended matches that have what rating needs and gives up those that never will; it returns how
// many it rated. In the order the matches ended.
func (s *Store) RateMatches(now time.Time) (int, error) {
	ctx, cancel := context.WithTimeout(context.Background(), 30*time.Second)
	defer cancel()
	type pending struct {
		id             int64
		kind, result   string
		lounge         bool
		started, ended int64
	}
	q, err := s.db.QueryContext(ctx, `SELECT id, kind, result, lounge, started, ended FROM matches
		WHERE rated = 0 AND ended IS NOT NULL ORDER BY ended, id LIMIT 500`)
	if err != nil {
		return 0, err
	}
	var todo []pending
	for q.Next() {
		var p pending
		if err := q.Scan(&p.id, &p.kind, &p.result, &p.lounge, &p.started, &p.ended); err != nil {
			q.Close()
			return 0, err
		}
		todo = append(todo, p)
	}
	q.Close()
	if err := q.Err(); err != nil {
		return 0, err
	}
	rated := 0
	for _, p := range todo {
		old := now.Sub(time.Unix(p.ended, 0)) >= rateWait
		board, wait := "", false
		switch {
		case p.lounge:
			// a cabinet match, whatever kind its room is (MEASURED 2026-12-19: the room of a cabinet's QUICK MATCH
			// is recorded as ranked, and no ranked results ever come for it)
			board = BoardLounge
		case p.kind == KindRanked && p.result == "agreed":
			board = BoardRanked
		case p.kind == KindRanked && p.result == "":
			wait = true // its ranked result has not settled
		case p.kind == KindPlayer && p.result == "":
			wait = true
		}
		done, err := s.rateMatch(ctx, p.id, board, p.ended, old || (board == "" && !wait))
		if err != nil {
			return rated, err
		}
		if done {
			rated++
		}
	}
	return rated, nil
}

// rateMatch rates one match on `board` when it has two players and a winner; `giveUp`: else it never will be.
func (s *Store) rateMatch(ctx context.Context, match int64, board string, ended int64, giveUp bool) (bool, error) {
	tx, err := s.db.BeginTx(ctx, nil)
	if err != nil {
		return false, err
	}
	defer tx.Rollback()
	q, err := tx.QueryContext(ctx, `SELECT steam_id, won FROM match_players WHERE match_id = ? ORDER BY rowid`, match)
	if err != nil {
		return false, err
	}
	var ids []uint64
	var won []sql.NullInt64
	for q.Next() {
		var id int64
		var w sql.NullInt64
		if err := q.Scan(&id, &w); err != nil {
			q.Close()
			return false, err
		}
		ids, won = append(ids, uint64(id)), append(won, w)
	}
	q.Close()
	if err := q.Err(); err != nil {
		return false, err
	}
	rateable := board != "" && len(ids) == 2 && won[0].Valid && won[1].Valid && won[0].Int64+won[1].Int64 == 1
	if !rateable {
		if !giveUp {
			return false, nil
		}
		if _, err := tx.ExecContext(ctx, `UPDATE matches SET rated = ? WHERE id = ?`, ratedNever, match); err != nil {
			return false, err
		}
		return false, tx.Commit()
	}
	type row struct {
		r                         glicko.Rating
		games, wins, streak, best int
		peak                      float64
		last                      int64
	}
	var rows [2]row
	for i, id := range ids {
		rows[i].r = glicko.New()
		err := tx.QueryRowContext(ctx, `SELECT rating, deviation, vol, games, wins, streak, best_streak, peak, last FROM ratings
			WHERE board = ? AND steam_id = ?`, board, int64(id)).Scan(&rows[i].r.Rating, &rows[i].r.Deviation, &rows[i].r.Vol,
			&rows[i].games, &rows[i].wins, &rows[i].streak, &rows[i].best, &rows[i].peak, &rows[i].last)
		if err != nil && !errors.Is(err, sql.ErrNoRows) {
			return false, err
		}
	}
	before := [2]glicko.Rating{rows[0].r, rows[1].r}
	for i, id := range ids {
		x := &rows[i]
		days := 0.0
		if x.games > 0 && ended > x.last {
			days = float64(ended-x.last) / 86400
		}
		score := float64(won[i].Int64)
		after := glicko.Play(before[i], before[1-i], score, days)
		x.games++
		if score == 1 {
			x.wins++
			x.streak++
			x.best = max(x.best, x.streak)
		} else {
			x.streak = 0
		}
		if !after.Provisional() && after.Rating > x.peak {
			x.peak = after.Rating
		}
		if _, err := tx.ExecContext(ctx, `INSERT INTO ratings (board, steam_id, rating, deviation, vol, games, wins, streak, best_streak, peak, last)
			VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?) ON CONFLICT (board, steam_id) DO UPDATE SET rating = excluded.rating,
			deviation = excluded.deviation, vol = excluded.vol, games = excluded.games, wins = excluded.wins, streak = excluded.streak,
			best_streak = excluded.best_streak, peak = excluded.peak, last = excluded.last`,
			board, int64(id), after.Rating, after.Deviation, after.Vol, x.games, x.wins, x.streak, x.best, x.peak, max(ended, x.last)); err != nil {
			return false, err
		}
		if _, err := tx.ExecContext(ctx, `UPDATE match_players SET rating = ?, delta = ? WHERE match_id = ? AND steam_id = ?`,
			after.Rating, after.Rating-before[i].Rating, match, int64(id)); err != nil {
			return false, err
		}
		if err := ensurePublicID(ctx, tx, id); err != nil {
			return false, err
		}
	}
	if _, err := tx.ExecContext(ctx, `UPDATE matches SET rated = ? WHERE id = ?`, ratedDone, match); err != nil {
		return false, err
	}
	return true, tx.Commit()
}

// ---- what the public pages read

// RatedPlayer is a player's row on a board.
type RatedPlayer struct {
	PID         string
	Name        string
	Rank        int // 1 = first; 0 while the rating is provisional
	Rating      float64
	Deviation   float64
	Provisional bool
	Games, Wins int
	Streak      int
	BestStreak  int
	Peak        float64
	Last        time.Time
	Fighters    []int // the two fighters played most on this board's kind of match
}

const ratedCols = `p.pid, COALESCE(n.name, 'PLAYER'), r.rating, r.deviation, r.games, r.wins, r.streak, r.best_streak, r.peak, r.last`
const ratedFrom = ` FROM ratings r JOIN public_ids p ON p.steam_id = r.steam_id LEFT JOIN players n ON n.steam_id = r.steam_id `

func scanRated(row interface{ Scan(...any) error }, now time.Time) (RatedPlayer, error) {
	var p RatedPlayer
	var last int64
	if err := row.Scan(&p.PID, &p.Name, &p.Rating, &p.Deviation, &p.Games, &p.Wins, &p.Streak, &p.BestStreak, &p.Peak, &last); err != nil {
		return p, err
	}
	p.Last = time.Unix(last, 0)
	// what the deviation is today: a rating grows unsure while its player is away
	aged := glicko.Rating{Rating: p.Rating, Deviation: p.Deviation, Vol: glicko.StartVol}.Aged(now.Sub(p.Last).Hours() / 24)
	p.Deviation, p.Provisional = aged.Deviation, aged.Provisional()
	return p, nil
}

// Leaderboard is a page of a board, best first: the players whose rating is sure enough to rank (stored deviation;
// a long absence shows as Provisional on the row), and how many there are.
func (s *Store) Leaderboard(board string, offset, count int, now time.Time) ([]RatedPlayer, int, error) {
	ctx, cancel := context.WithTimeout(context.Background(), readTimeout)
	defer cancel()
	count, offset = min(max(count, 1), 100), max(offset, 0)
	var total int
	if err := s.db.QueryRowContext(ctx, `SELECT COUNT(*) FROM ratings WHERE board = ? AND deviation <= ?`, board,
		glicko.ProvisionalDeviation).Scan(&total); err != nil {
		return nil, 0, err
	}
	q, err := s.db.QueryContext(ctx, `SELECT `+ratedCols+ratedFrom+`WHERE r.board = ? AND r.deviation <= ?
		ORDER BY r.rating DESC, r.steam_id LIMIT ? OFFSET ?`, board, glicko.ProvisionalDeviation, count, offset)
	if err != nil {
		return nil, 0, err
	}
	defer q.Close()
	var out []RatedPlayer
	for q.Next() {
		p, err := scanRated(q, now)
		if err != nil {
			return nil, 0, err
		}
		p.Rank = offset + len(out) + 1
		out = append(out, p)
	}
	if err := q.Err(); err != nil {
		return nil, 0, err
	}
	for i := range out {
		if out[i].Fighters, err = s.mainFighters(ctx, out[i].PID, board); err != nil {
			return nil, 0, err
		}
	}
	return out, total, nil
}

// mainFighters: the two fighters a player played most in the matches of a board's kind.
func (s *Store) mainFighters(ctx context.Context, pid, board string) ([]int, error) {
	q, err := s.db.QueryContext(ctx, `SELECT c.char_id FROM match_chars c JOIN matches m ON m.id = c.match_id
		WHERE c.steam_id = (SELECT steam_id FROM public_ids WHERE pid = ?) AND `+boardMatches(board)+`
		GROUP BY c.char_id ORDER BY COUNT(*) DESC, c.char_id LIMIT 2`, pid)
	if err != nil {
		return nil, err
	}
	defer q.Close()
	var out []int
	for q.Next() {
		var c int
		if err := q.Scan(&c); err != nil {
			return nil, err
		}
		out = append(out, c)
	}
	return out, q.Err()
}

// boardMatches: the condition (on matches m) for the matches a board rates.
func boardMatches(board string) string {
	if board == BoardLounge {
		return `m.lounge = 1`
	}
	return `m.kind = 'ranked' AND m.lounge = 0`
}

// RatedPlayerOf is a player's row on a board with their rank; ok false when they have none.
func (s *Store) RatedPlayerOf(pid, board string, now time.Time) (RatedPlayer, bool, error) {
	ctx, cancel := context.WithTimeout(context.Background(), readTimeout)
	defer cancel()
	p, err := scanRated(s.db.QueryRowContext(ctx, `SELECT `+ratedCols+ratedFrom+`WHERE r.board = ? AND p.pid = ?`, board, pid), now)
	if errors.Is(err, sql.ErrNoRows) {
		return p, false, nil
	}
	if err != nil {
		return p, false, err
	}
	var stored float64
	if err := s.db.QueryRowContext(ctx, `SELECT r.deviation FROM ratings r JOIN public_ids p ON p.steam_id = r.steam_id
		WHERE r.board = ? AND p.pid = ?`, board, pid).Scan(&stored); err != nil {
		return p, false, err
	}
	if stored <= glicko.ProvisionalDeviation {
		if err := s.db.QueryRowContext(ctx, `SELECT 1 + COUNT(*) FROM ratings WHERE board = ? AND deviation <= ? AND rating > ?`,
			board, glicko.ProvisionalDeviation, p.Rating).Scan(&p.Rank); err != nil {
			return p, false, err
		}
	}
	p.Fighters, err = s.mainFighters(ctx, pid, board)
	return p, true, err
}

// PublicPlayer is what the public pages say of a player besides their ratings.
type PublicPlayer struct {
	PID       string
	Name      string
	FirstSeen time.Time
	LastSeen  time.Time
}

// PublicIDs gives the public ids of the players among `ids` that have one (a player gets one with their first kept
// match result).
func (s *Store) PublicIDs(ids []uint64) (map[uint64]string, error) {
	out := map[uint64]string{}
	if len(ids) == 0 {
		return out, nil
	}
	ctx, cancel := context.WithTimeout(context.Background(), readTimeout)
	defer cancel()
	marks := strings.Repeat(",?", len(ids))[1:]
	args := make([]any, len(ids))
	for i, id := range ids {
		args[i] = int64(id)
	}
	q, err := s.db.QueryContext(ctx, `SELECT steam_id, pid FROM public_ids WHERE steam_id IN (`+marks+`)`, args...)
	if err != nil {
		return nil, err
	}
	defer q.Close()
	for q.Next() {
		var id int64
		var pid string
		if err := q.Scan(&id, &pid); err != nil {
			return nil, err
		}
		out[uint64(id)] = pid
	}
	return out, q.Err()
}

// PublicPlayerOf finds a player by public id.
func (s *Store) PublicPlayerOf(pid string) (PublicPlayer, bool, error) {
	ctx, cancel := context.WithTimeout(context.Background(), readTimeout)
	defer cancel()
	p := PublicPlayer{PID: pid}
	var first, last int64
	err := s.db.QueryRowContext(ctx, `SELECT COALESCE(n.name, 'PLAYER'), COALESCE(n.first_seen, 0), COALESCE(n.last_seen, 0)
		FROM public_ids p LEFT JOIN players n ON n.steam_id = p.steam_id WHERE p.pid = ?`, pid).Scan(&p.Name, &first, &last)
	if errors.Is(err, sql.ErrNoRows) {
		return p, false, nil
	}
	p.FirstSeen, p.LastSeen = time.Unix(first, 0), time.Unix(last, 0)
	return p, err == nil, err
}

// SearchPlayers finds players with public pages whose name contains `text` (any case), the ones seen last first.
func (s *Store) SearchPlayers(text string, count int) ([]PublicPlayer, error) {
	ctx, cancel := context.WithTimeout(context.Background(), readTimeout)
	defer cancel()
	like := `%` + strings.NewReplacer(`\`, `\\`, `%`, `\%`, `_`, `\_`).Replace(text) + `%`
	q, err := s.db.QueryContext(ctx, `SELECT p.pid, n.name, n.first_seen, n.last_seen FROM public_ids p
		JOIN players n ON n.steam_id = p.steam_id WHERE n.name LIKE ? ESCAPE '\' ORDER BY n.last_seen DESC LIMIT ?`,
		like, min(max(count, 1), 50))
	if err != nil {
		return nil, err
	}
	defer q.Close()
	var out []PublicPlayer
	for q.Next() {
		var p PublicPlayer
		var first, last int64
		if err := q.Scan(&p.PID, &p.Name, &first, &last); err != nil {
			return nil, err
		}
		p.FirstSeen, p.LastSeen = time.Unix(first, 0), time.Unix(last, 0)
		out = append(out, p)
	}
	return out, q.Err()
}

// PublicMatch is a match with a known winner, as the public pages show it.
type PublicMatch struct {
	ID      int64
	Board   string // BoardRanked, BoardLounge, or "" (a Player Match)
	Started time.Time
	Ended   time.Time
	Stage   int // -1 not known
	Sides   []PublicSide
}

// PublicSide is one PC's side of a PublicMatch.
type PublicSide struct {
	PID      string
	Name     string // as the player was called then
	Won      bool
	Rounds   int      // -1 not known
	Rating   *float64 // after the match, when it was rated
	Delta    *float64
	Fighters []int
}

// PublicMatches is the newest matches with a known winner, before match id `before` (0 = the newest): every
// player's (pid ""), or one player's.
func (s *Store) PublicMatches(pid string, before int64, count int) ([]PublicMatch, error) {
	ctx, cancel := context.WithTimeout(context.Background(), readTimeout)
	defer cancel()
	count = min(max(count, 1), 100)
	where, args := `m.ended IS NOT NULL AND EXISTS (SELECT 1 FROM match_players w WHERE w.match_id = m.id AND w.won = 1)`, []any{}
	if before > 0 {
		where += ` AND m.id < ?`
		args = append(args, before)
	}
	if pid != "" {
		where += ` AND m.id IN (SELECT match_id FROM match_players WHERE steam_id = (SELECT steam_id FROM public_ids WHERE pid = ?))`
		args = append(args, pid)
	}
	q, err := s.db.QueryContext(ctx, `SELECT m.id, m.kind, m.result, m.lounge, m.started, m.ended, COALESCE(m.stage, -1) FROM matches m
		WHERE `+where+` ORDER BY m.id DESC LIMIT ?`, append(args, count)...)
	if err != nil {
		return nil, err
	}
	var out []PublicMatch
	at := map[int64]int{}
	for q.Next() {
		var m PublicMatch
		var kind, result string
		var lounge bool
		var started, ended int64
		if err := q.Scan(&m.ID, &kind, &result, &lounge, &started, &ended, &m.Stage); err != nil {
			q.Close()
			return nil, err
		}
		switch {
		case lounge:
			m.Board = BoardLounge
		case kind == KindRanked && result != "" && result != "unreported":
			m.Board = BoardRanked
		}
		m.Started, m.Ended = time.Unix(started, 0), time.Unix(ended, 0)
		at[m.ID] = len(out)
		out = append(out, m)
	}
	q.Close()
	if err := q.Err(); err != nil || len(out) == 0 {
		return out, err
	}
	ids := make([]any, 0, len(out))
	for _, m := range out {
		ids = append(ids, m.ID)
	}
	in := `(?` + strings.Repeat(",?", len(ids)-1) + `)`
	q, err = s.db.QueryContext(ctx, `SELECT a.match_id, a.steam_id, COALESCE(p.pid, ''), a.name, COALESCE(a.won, 0), COALESCE(a.rounds, -1),
		a.rating, a.delta FROM match_players a LEFT JOIN public_ids p ON p.steam_id = a.steam_id
		WHERE a.match_id IN `+in+` ORDER BY a.match_id, a.rowid`, ids...)
	if err != nil {
		return nil, err
	}
	type key struct {
		match int64
		steam int64
	}
	var order []key
	sides := map[key]PublicSide{}
	for q.Next() {
		var k key
		var sd PublicSide
		var rating, delta sql.NullFloat64
		if err := q.Scan(&k.match, &k.steam, &sd.PID, &sd.Name, &sd.Won, &sd.Rounds, &rating, &delta); err != nil {
			q.Close()
			return nil, err
		}
		if rating.Valid && delta.Valid {
			sd.Rating, sd.Delta = &rating.Float64, &delta.Float64
		}
		sides[k] = sd
		order = append(order, k)
	}
	q.Close()
	if err := q.Err(); err != nil {
		return nil, err
	}
	q, err = s.db.QueryContext(ctx, `SELECT match_id, steam_id, char_id FROM match_chars WHERE match_id IN `+in+` ORDER BY match_id, steam_id, slot`, ids...)
	if err != nil {
		return nil, err
	}
	defer q.Close()
	for q.Next() {
		var k key
		var c int
		if err := q.Scan(&k.match, &k.steam, &c); err != nil {
			return nil, err
		}
		if sd, ok := sides[k]; ok {
			sd.Fighters = append(sd.Fighters, c)
			sides[k] = sd
		}
	}
	for _, k := range order {
		i := at[k.match]
		out[i].Sides = append(out[i].Sides, sides[k])
	}
	return out, q.Err()
}

// FighterStat is how a fighter did: the sides that picked it and how many of them won.
type FighterStat struct {
	Fighter     int
	Picks, Wins int
}

// FighterStats is every fighter's picks and wins in the matches of a board's kind with a known winner: all players'
// (pid ""), or one player's. Most picked first.
func (s *Store) FighterStats(pid, board string) ([]FighterStat, error) {
	ctx, cancel := context.WithTimeout(context.Background(), readTimeout)
	defer cancel()
	where, args := boardMatches(board)+` AND a.won IS NOT NULL`, []any{}
	if pid != "" {
		where += ` AND c.steam_id = (SELECT steam_id FROM public_ids WHERE pid = ?)`
		args = append(args, pid)
	}
	q, err := s.db.QueryContext(ctx, `SELECT c.char_id, COUNT(*), SUM(a.won) FROM match_chars c
		JOIN match_players a ON a.match_id = c.match_id AND a.steam_id = c.steam_id
		JOIN matches m ON m.id = c.match_id WHERE `+where+` GROUP BY c.char_id ORDER BY COUNT(*) DESC, c.char_id`, args...)
	if err != nil {
		return nil, err
	}
	defer q.Close()
	var out []FighterStat
	for q.Next() {
		var f FighterStat
		if err := q.Scan(&f.Fighter, &f.Picks, &f.Wins); err != nil {
			return nil, err
		}
		out = append(out, f)
	}
	return out, q.Err()
}

// BoardTotals is a board in numbers: its players (ranked ones, and all with a rating) and its rated matches.
type BoardTotals struct {
	Ranked, Players, Matches int
}

// Totals counts a board.
func (s *Store) Totals(board string) (BoardTotals, error) {
	ctx, cancel := context.WithTimeout(context.Background(), readTimeout)
	defer cancel()
	var t BoardTotals
	err := s.db.QueryRowContext(ctx, `SELECT COALESCE(SUM(deviation <= ?), 0), COUNT(*), COALESCE(SUM(games), 0) / 2 FROM ratings WHERE board = ?`,
		glicko.ProvisionalDeviation, board).Scan(&t.Ranked, &t.Players, &t.Matches)
	return t, err
}

// Records are a board's players by something other than their rating.
const (
	RecordBestStreak = "best_streak" // the longest run of wins
	RecordStreak     = "streak"      // the run of wins they are on
	RecordGames      = "games"       // the most rated matches
)

// TopBy is the first `count` players of a board by a record (any rating, also a provisional one), the best first;
// players with nothing of it are left out.
func (s *Store) TopBy(board, record string, count int, now time.Time) ([]RatedPlayer, error) {
	if record != RecordBestStreak && record != RecordStreak && record != RecordGames {
		return nil, errors.New("no such record")
	}
	ctx, cancel := context.WithTimeout(context.Background(), readTimeout)
	defer cancel()
	q, err := s.db.QueryContext(ctx, `SELECT `+ratedCols+ratedFrom+`WHERE r.board = ? AND r.`+record+` > 0
		ORDER BY r.`+record+` DESC, r.rating DESC, r.steam_id LIMIT ?`, board, min(max(count, 1), 50))
	if err != nil {
		return nil, err
	}
	defer q.Close()
	var out []RatedPlayer
	for q.Next() {
		p, err := scanRated(q, now)
		if err != nil {
			return nil, err
		}
		out = append(out, p)
	}
	return out, q.Err()
}

// HourlyMatches counts the matches of a board's kind with a kept winner that ended since `since`, by the hour of
// the day they ended in (UTC, 0..23).
func (s *Store) HourlyMatches(board string, since time.Time) ([24]int, error) {
	ctx, cancel := context.WithTimeout(context.Background(), readTimeout)
	defer cancel()
	var out [24]int
	q, err := s.db.QueryContext(ctx, `SELECT (m.ended / 3600) % 24, COUNT(*) FROM matches m WHERE `+boardMatches(board)+`
		AND m.ended >= ? AND EXISTS (SELECT 1 FROM match_players w WHERE w.match_id = m.id AND w.won = 1) GROUP BY 1`, since.Unix())
	if err != nil {
		return out, err
	}
	defer q.Close()
	for q.Next() {
		var hour, n int
		if err := q.Scan(&hour, &n); err != nil {
			return out, err
		}
		if hour >= 0 && hour < 24 {
			out[hour] = n
		}
	}
	return out, q.Err()
}
