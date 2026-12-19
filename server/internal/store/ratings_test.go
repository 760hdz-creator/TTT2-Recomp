package store

import (
	"testing"
	"time"
)

func TestRatings(t *testing.T) {
	s, err := Open(tempDB(t))
	if err != nil {
		t.Fatal(err)
	}
	defer s.Close()
	const a, b, c = uint64(76561198000000001), uint64(76561198000000002), uint64(76561198000000003)
	for i, id := range []uint64{a, b, c} {
		if _, err := s.db.Exec(`INSERT INTO players (steam_id, name, verified, first_seen, last_seen, logins) VALUES (?, ?, 1, 1, ?, 1)`,
			int64(id), []string{"ALPHA", "BRAVO", "CHARLIE"}[i], 100+i); err != nil {
			t.Fatal(err)
		}
	}
	t0 := time.Unix(1_800_000_000, 0)
	// play: one match of `kind` between x and y that x wins, `at` minutes after t0
	play := func(kind string, lounge bool, x, y uint64, at int, result string) int64 {
		t.Helper()
		start := t0.Add(time.Duration(at) * time.Minute)
		id, err := s.OpenMatch(uint64(1000+at), kind, start)
		if err != nil {
			t.Fatal(err)
		}
		for _, p := range []uint64{x, y} {
			if err := s.AddMatchPlayer(id, p, "THEN", 1, true); err != nil {
				t.Fatal(err)
			}
		}
		if err := s.SetMatchResult(id, 5, lounge, []MatchSide{{x, true, 3, []int{10, 11}}, {y, false, 1, []int{20, 21}},
			{c + 99, true, 3, nil}}); err != nil { // not in the match: ignored
			t.Fatal(err)
		}
		if err := s.EndMatch(id, start.Add(3*time.Minute), ""); err != nil {
			t.Fatal(err)
		}
		if result != "" {
			if _, err := s.db.Exec(`UPDATE matches SET result = ? WHERE id = ?`, result, id); err != nil {
				t.Fatal(err)
			}
		}
		return id
	}
	now := t0.Add(2 * time.Hour)
	// a ranked match whose result has not settled waits
	waiting := play(KindRanked, false, a, b, 0, "")
	if n, err := s.RateMatches(t0.Add(5 * time.Minute)); err != nil || n != 0 {
		t.Fatalf("unsettled ranked match: rated %d, %v", n, err)
	}
	if _, err := s.db.Exec(`UPDATE matches SET result = 'agreed' WHERE id = ?`, waiting); err != nil {
		t.Fatal(err)
	}
	for i := 1; i <= 24; i++ {
		if i%4 == 0 {
			play(KindRanked, false, b, a, i*2, "agreed")
		} else {
			play(KindRanked, false, a, b, i*2, "agreed")
		}
	}
	play(KindRanked, false, b, a, 80, "disagreed")      // never rated
	play(KindPlayer, false, b, a, 85, "ended")          // a plain Player Match: never rated
	lounge := play(KindPlayer, true, c, a, 90, "ended") // a cabinet match: the lounge board
	if n, err := s.RateMatches(now); err != nil || n != 26 {
		t.Fatalf("rated %d, %v; want 26", n, err)
	}
	if n, err := s.RateMatches(now); err != nil || n != 0 {
		t.Fatalf("rated again: %d, %v", n, err)
	}
	var left int
	s.db.QueryRow(`SELECT COUNT(*) FROM matches WHERE rated = 0`).Scan(&left)
	if left != 0 {
		t.Fatalf("%d matches still to rate", left)
	}

	board, total, err := s.Leaderboard(BoardRanked, 0, 10, now)
	if err != nil || total != 2 || len(board) != 2 {
		t.Fatalf("ranked board: %d of %d, %v", len(board), total, err)
	}
	top, last := board[0], board[1]
	if top.Name != "ALPHA" || top.Rank != 1 || top.Games != 25 || top.Wins != 19 || top.Streak != 0 || top.BestStreak != 4 ||
		top.Rating <= 1500 || top.Peak < top.Rating || top.Provisional || len(top.Fighters) != 2 || top.Fighters[0] != 10 || top.Fighters[1] != 11 {
		t.Fatalf("first: %+v", top)
	}
	if last.Name != "BRAVO" || last.Rank != 2 || last.Wins != 6 || last.Streak != 1 || last.Rating >= 1500 || len(last.Fighters) != 2 {
		t.Fatalf("second: %+v", last)
	}
	if len(top.PID) != 13 || top.PID == last.PID {
		t.Fatalf("public ids %q %q", top.PID, last.PID)
	}
	if p, ok, err := s.RatedPlayerOf(last.PID, BoardRanked, now); err != nil || !ok || p.Rank != 2 || p.Games != 25 {
		t.Fatalf("player on the board: %+v %v %v", p, ok, err)
	}
	// the lounge board: one game each - both provisional, nobody ranked
	if rows, total, _ := s.Leaderboard(BoardLounge, 0, 10, now); total != 0 || len(rows) != 0 {
		t.Fatalf("lounge board: %d rows", len(rows))
	}
	if p, ok, _ := s.RatedPlayerOf(top.PID, BoardLounge, now); !ok || p.Rank != 0 || !p.Provisional || p.Games != 1 || p.Wins != 0 {
		t.Fatalf("lounge rating: %+v %v", p, ok)
	}
	if tot, _ := s.Totals(BoardRanked); tot.Ranked != 2 || tot.Players != 2 || tot.Matches != 25 {
		t.Fatalf("totals %+v", tot)
	}
	// a year away: provisional on the row
	if p, _, _ := s.RatedPlayerOf(top.PID, BoardRanked, now.AddDate(3, 0, 0)); !p.Provisional {
		t.Fatalf("three years away: %+v", p)
	}

	ms, err := s.PublicMatches("", 0, 100)
	if err != nil || len(ms) != 28 {
		t.Fatalf("%d public matches, %v", len(ms), err)
	}
	if m := ms[0]; m.ID != lounge || m.Board != BoardLounge || m.Stage != 5 || len(m.Sides) != 2 || !m.Sides[0].Won ||
		m.Sides[0].Name != "THEN" || m.Sides[0].Rounds != 3 || m.Sides[0].Rating == nil || *m.Sides[0].Delta <= 0 ||
		len(m.Sides[1].Fighters) != 2 || m.Sides[1].Fighters[1] != 21 || m.Sides[1].PID != top.PID {
		t.Fatalf("newest match: %+v", m)
	}
	if m := ms[1]; m.Board != "" || m.Sides[0].Rating != nil {
		t.Fatalf("the Player Match: %+v", m)
	}
	if mine, _ := s.PublicMatches(last.PID, 0, 100); len(mine) != 27 {
		t.Fatalf("BRAVO's matches: %d", len(mine))
	}
	if page, _ := s.PublicMatches("", ms[2].ID, 3); len(page) != 3 || page[0].ID >= ms[2].ID {
		t.Fatalf("a page: %+v", page)
	}

	fs, err := s.FighterStats("", BoardRanked)
	if err != nil || len(fs) != 4 || fs[0].Picks != 26 {
		t.Fatalf("fighters: %+v %v", fs, err)
	}
	for _, f := range fs {
		// the winner's fighters are 10 and 11 in every match, also in the one the games disagreed on
		if want := map[int]int{10: 26, 11: 26, 20: 0, 21: 0}[f.Fighter]; f.Wins != want || f.Picks != 26 {
			t.Fatalf("fighter %d: %d wins of %d, want %d", f.Fighter, f.Wins, f.Picks, want)
		}
	}
	if mine, _ := s.FighterStats(last.PID, BoardRanked); len(mine) != 4 || mine[0].Fighter != 20 || mine[0].Picks != 19 || mine[0].Wins != 0 {
		t.Fatalf("BRAVO's ranked fighters: %+v", mine)
	}
	if fs, _ := s.FighterStats(top.PID, BoardLounge); len(fs) != 2 || fs[0].Fighter != 20 || fs[0].Wins != 0 {
		t.Fatalf("ALPHA's lounge fighters: %+v", fs)
	}

	if found, _ := s.SearchPlayers("rav", 10); len(found) != 1 || found[0].Name != "BRAVO" || found[0].PID != last.PID {
		t.Fatalf("search: %+v", found)
	}
	if found, _ := s.SearchPlayers("%", 10); len(found) != 0 {
		t.Fatalf("search %%: %+v", found)
	}
	if p, ok, _ := s.PublicPlayerOf(top.PID); !ok || p.Name != "ALPHA" {
		t.Fatalf("player %+v", p)
	}
	if _, ok, _ := s.PublicPlayerOf("nobody"); ok {
		t.Fatal("found nobody")
	}
}
