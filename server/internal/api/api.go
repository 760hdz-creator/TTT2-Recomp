// Package api is the server's public API: read-only JSON for a leaderboard site (ratings, player pages, match
// results, fighters, who is online), plain HTTP on its own port. Players are named by their profile name and the
// random id the database gives them (store.public_ids) - never by Steam ID or address.
//
// The server may run on a small machine and the API is open to anyone, so every answer is kept a few seconds and
// given again to whoever asks the same (the database is asked at most once per address in that time), each address
// may ask a few times a second, and an answer is at most a page of rows.
package api

import (
	"encoding/json"
	"errors"
	"log"
	"net"
	"net/http"
	"strconv"
	"strings"
	"sync"
	"time"

	"ttt2-server/internal/store"
)

// DB is what the API reads (internal/store).
type DB interface {
	Leaderboard(board string, offset, count int, now time.Time) ([]store.RatedPlayer, int, error)
	RatedPlayerOf(pid, board string, now time.Time) (store.RatedPlayer, bool, error)
	PublicPlayerOf(pid string) (store.PublicPlayer, bool, error)
	SearchPlayers(text string, count int) ([]store.PublicPlayer, error)
	PublicMatches(pid string, before int64, count int) ([]store.PublicMatch, error)
	FighterStats(pid, board string) ([]store.FighterStat, error)
	Totals(board string) (store.BoardTotals, error)
	TopBy(board, record string, count int, now time.Time) ([]store.RatedPlayer, error)
	HourlyMatches(board string, since time.Time) ([24]int, error)
	PublicIDs(ids []uint64) (map[uint64]string, error)
}

// Live is what the API says of the running server (the hub).
type Live struct {
	Name, Region      string
	Online, InMatches int
	Lounges           []Lounge // the open Fighting Lounges, by lobby
	Lobbies, Capacity int      // the lobby list: how many lobbies, and the players one lounge holds
}

// Lounge is one open lounge (the hub's word; players by Steam ID, which the answers never carry).
type Lounge struct {
	Lobby    int // 1..Lobbies of Live
	Since    time.Time
	Members  int
	Players  []LoungePlayer // the members connected to this server
	Cabinets []LoungeCabinet
}

type LoungePlayer struct {
	SteamID uint64
	Name    string
}

type LoungeCabinet struct {
	Number, Stage, Queue, Matches, Streak int // Stage -1: random
	Playing                               bool
	Seats                                 [2]uint64 // 0: free
	Ready                                 [2]bool
	Champion                              uint64
}

const (
	PageSize    = 50
	keep        = 10 * time.Second // an answer is given again this long
	keepLive    = 3 * time.Second  // ... one about who is online
	maxKept     = 4096
	perSecond   = 5.0 // requests per address
	burst       = 30.0
	maxVisitors = 16384
)

var boards = []string{store.BoardRanked, store.BoardLounge}

// API answers the public requests.
type API struct {
	db   DB
	live func() Live
	log  *log.Logger
	now  func() time.Time

	mu       sync.Mutex
	kept     map[string]answer
	visitors map[string]*visitor
}

type answer struct {
	body   []byte
	status int
	until  time.Time
}

type visitor struct {
	tokens float64
	seen   time.Time
}

// New makes the API over a database and the running server.
func New(db DB, live func() Live, logger *log.Logger) *API {
	return &API{db: db, live: live, log: logger, now: time.Now, kept: map[string]answer{}, visitors: map[string]*visitor{}}
}

// Serve answers on the listener until it is closed.
func (a *API) Serve(l net.Listener) error {
	srv := &http.Server{Handler: a, ReadHeaderTimeout: 5 * time.Second, ReadTimeout: 10 * time.Second,
		WriteTimeout: 15 * time.Second, IdleTimeout: 60 * time.Second, MaxHeaderBytes: 8 << 10}
	return srv.Serve(l)
}

var errNotFound = errors.New("not found")
var errBadRequest = errors.New("bad request")

func (a *API) ServeHTTP(w http.ResponseWriter, r *http.Request) {
	h := w.Header()
	h.Set("Content-Type", "application/json; charset=utf-8")
	h.Set("Access-Control-Allow-Origin", "*")
	h.Set("X-Content-Type-Options", "nosniff")
	if r.Method != http.MethodGet && r.Method != http.MethodHead {
		h.Set("Allow", "GET, HEAD")
		writeError(w, http.StatusMethodNotAllowed, "GET only")
		return
	}
	now := a.now()
	if !a.allow(r, now) {
		h.Set("Retry-After", "2")
		writeError(w, http.StatusTooManyRequests, "too many requests")
		return
	}
	route, ttl := a.route(r.URL.Path)
	if route == nil {
		writeError(w, http.StatusNotFound, "no such address")
		return
	}
	key := r.URL.Path + "?" + r.URL.Query().Encode()
	if len(key) > 300 {
		writeError(w, http.StatusBadRequest, "bad request")
		return
	}
	a.mu.Lock()
	ans, ok := a.kept[key]
	a.mu.Unlock()
	if !ok || !now.Before(ans.until) {
		ans = a.answer(route, r, now, ttl)
		a.mu.Lock()
		if len(a.kept) >= maxKept {
			for k, v := range a.kept {
				if !now.Before(v.until) {
					delete(a.kept, k)
				}
			}
			if len(a.kept) >= maxKept {
				a.kept = map[string]answer{}
			}
		}
		a.kept[key] = ans
		a.mu.Unlock()
	}
	h.Set("Cache-Control", "public, max-age="+strconv.Itoa(int(ttl/time.Second)))
	w.WriteHeader(ans.status)
	if r.Method != http.MethodHead {
		w.Write(ans.body)
	}
}

func (a *API) answer(route func(*http.Request, time.Time) (any, error), r *http.Request, now time.Time, ttl time.Duration) answer {
	v, err := route(r, now)
	status := http.StatusOK
	switch {
	case errors.Is(err, errNotFound):
		status, v = http.StatusNotFound, map[string]string{"error": "not found"}
	case errors.Is(err, errBadRequest):
		status, v = http.StatusBadRequest, map[string]string{"error": "bad request"}
	case err != nil:
		a.log.Printf("public API: %s: %v", r.URL.Path, err)
		status, v = http.StatusServiceUnavailable, map[string]string{"error": "try again in a moment"}
	}
	body, err := json.Marshal(v)
	if err != nil {
		status, body = http.StatusInternalServerError, []byte(`{"error":"internal"}`)
	}
	return answer{body, status, now.Add(ttl)}
}

func writeError(w http.ResponseWriter, status int, text string) {
	w.WriteHeader(status)
	json.NewEncoder(w).Encode(map[string]string{"error": text})
}

// allow: the address's rate. Behind a proxy on the same machine or a private network, the proxy names the visitor.
func (a *API) allow(r *http.Request, now time.Time) bool {
	host, _, err := net.SplitHostPort(r.RemoteAddr)
	if err != nil {
		host = r.RemoteAddr
	}
	if ip := net.ParseIP(host); ip != nil && (ip.IsLoopback() || ip.IsPrivate()) {
		if f := strings.TrimSpace(strings.Split(r.Header.Get("X-Forwarded-For"), ",")[0]); f != "" && net.ParseIP(f) != nil {
			host = f
		}
	}
	a.mu.Lock()
	defer a.mu.Unlock()
	v := a.visitors[host]
	if v == nil {
		if len(a.visitors) >= maxVisitors {
			for k, x := range a.visitors {
				if now.Sub(x.seen) > time.Minute {
					delete(a.visitors, k)
				}
			}
			if len(a.visitors) >= maxVisitors {
				return false
			}
		}
		v = &visitor{tokens: burst, seen: now}
		a.visitors[host] = v
	}
	v.tokens = min(burst, v.tokens+now.Sub(v.seen).Seconds()*perSecond)
	v.seen = now
	if v.tokens < 1 {
		return false
	}
	v.tokens--
	return true
}

func (a *API) route(path string) (func(*http.Request, time.Time) (any, error), time.Duration) {
	switch path {
	case "/v1/home":
		return a.home, keepLive
	case "/v1/leaderboard":
		return a.leaderboard, keep
	case "/v1/player":
		return a.player, keep
	case "/v1/player/matches":
		return a.matches, keep
	case "/v1/matches":
		return a.matches, keep
	case "/v1/fighters":
		return a.fighters, 6 * keep
	case "/v1/search":
		return a.search, keep
	case "/v1/records":
		return a.records, 3 * keep
	case "/v1/lounge":
		return a.lounge, keepLive
	}
	return nil, 0
}

// ---- the answers

type jsonBoard struct {
	Ranked  int `json:"ranked"`  // players with a rank
	Players int `json:"players"` // players with a rating
	Matches int `json:"matches"` // rated matches
}

type jsonRating struct {
	ID          string  `json:"id,omitempty"`
	Name        string  `json:"name,omitempty"`
	Rank        int     `json:"rank"` // 0: not ranked yet
	Rating      int     `json:"rating"`
	Deviation   int     `json:"deviation"`
	Provisional bool    `json:"provisional"`
	Games       int     `json:"games"`
	Wins        int     `json:"wins"`
	Losses      int     `json:"losses"`
	Streak      int     `json:"streak"`
	BestStreak  int     `json:"bestStreak"`
	Peak        int     `json:"peak"` // 0: never ranked
	Last        int64   `json:"last"` // unix seconds
	Fighters    []int   `json:"fighters"`
	WinRate     float64 `json:"winRate"`
}

func rating(p store.RatedPlayer, withPlayer bool) jsonRating {
	j := jsonRating{Rank: p.Rank, Rating: round(p.Rating), Deviation: round(p.Deviation), Provisional: p.Provisional,
		Games: p.Games, Wins: p.Wins, Losses: p.Games - p.Wins, Streak: p.Streak, BestStreak: p.BestStreak, Peak: round(p.Peak),
		Last: p.Last.Unix(), Fighters: orEmpty(p.Fighters)}
	if p.Provisional {
		j.Rank = 0
	}
	if p.Games > 0 {
		j.WinRate = float64(int(float64(p.Wins)/float64(p.Games)*1000+0.5)) / 10
	}
	if withPlayer {
		j.ID, j.Name = p.PID, p.Name
	}
	return j
}

func round(f float64) int {
	if f < 0 {
		return int(f - 0.5)
	}
	return int(f + 0.5)
}

func orEmpty(v []int) []int {
	if v == nil {
		return []int{}
	}
	return v
}

func board(r *http.Request) (string, error) {
	switch b := r.URL.Query().Get("board"); b {
	case "", store.BoardRanked:
		return store.BoardRanked, nil
	case store.BoardLounge:
		return b, nil
	}
	return "", errBadRequest
}

// validID: a public id (13 characters of base32).
func validID(id string) bool {
	if len(id) != 13 {
		return false
	}
	for _, c := range id {
		if !(c >= 'a' && c <= 'z') && !(c >= '2' && c <= '7') {
			return false
		}
	}
	return true
}

func (a *API) home(_ *http.Request, _ time.Time) (any, error) {
	l := a.live()
	out := struct {
		Server    string               `json:"server"`
		Region    string               `json:"region"`
		Online    int                  `json:"online"`
		InMatches int                  `json:"inMatches"`
		InLounge  int                  `json:"inLounge"`
		Boards    map[string]jsonBoard `json:"boards"`
	}{l.Name, l.Region, l.Online, l.InMatches, 0, map[string]jsonBoard{}}
	for _, lg := range l.Lounges {
		out.InLounge += lg.Members
	}
	for _, b := range boards {
		t, err := a.db.Totals(b)
		if err != nil {
			return nil, err
		}
		out.Boards[b] = jsonBoard{t.Ranked, t.Players, t.Matches}
	}
	return out, nil
}

func (a *API) leaderboard(r *http.Request, now time.Time) (any, error) {
	b, err := board(r)
	if err != nil {
		return nil, err
	}
	page := 1
	if p := r.URL.Query().Get("page"); p != "" {
		if page, err = strconv.Atoi(p); err != nil || page < 1 || page > 100000 {
			return nil, errBadRequest
		}
	}
	rows, total, err := a.db.Leaderboard(b, (page-1)*PageSize, PageSize, now)
	if err != nil {
		return nil, err
	}
	out := struct {
		Board   string       `json:"board"`
		Page    int          `json:"page"`
		PerPage int          `json:"perPage"`
		Total   int          `json:"total"`
		Players []jsonRating `json:"players"`
	}{b, page, PageSize, total, []jsonRating{}}
	for _, p := range rows {
		j := rating(p, true)
		j.Rank = p.Rank // its place on the board, also after a long absence
		out.Players = append(out.Players, j)
	}
	return out, nil
}

type jsonFighter struct {
	Fighter int     `json:"fighter"`
	Picks   int     `json:"picks"`
	Wins    int     `json:"wins"`
	WinRate float64 `json:"winRate"`
}

func fighterRows(fs []store.FighterStat) []jsonFighter {
	out := []jsonFighter{}
	for _, f := range fs {
		j := jsonFighter{Fighter: f.Fighter, Picks: f.Picks, Wins: f.Wins}
		if f.Picks > 0 {
			j.WinRate = float64(int(float64(f.Wins)/float64(f.Picks)*1000+0.5)) / 10
		}
		out = append(out, j)
	}
	return out
}

func (a *API) player(r *http.Request, now time.Time) (any, error) {
	id := r.URL.Query().Get("id")
	if !validID(id) {
		return nil, errBadRequest
	}
	p, ok, err := a.db.PublicPlayerOf(id)
	if err != nil {
		return nil, err
	}
	if !ok {
		return nil, errNotFound
	}
	out := struct {
		ID        string                   `json:"id"`
		Name      string                   `json:"name"`
		FirstSeen int64                    `json:"firstSeen"`
		LastSeen  int64                    `json:"lastSeen"`
		Ratings   map[string]*jsonRating   `json:"ratings"`
		Fighters  map[string][]jsonFighter `json:"fighters"`
	}{p.PID, p.Name, p.FirstSeen.Unix(), p.LastSeen.Unix(), map[string]*jsonRating{}, map[string][]jsonFighter{}}
	for _, b := range boards {
		rp, has, err := a.db.RatedPlayerOf(id, b, now)
		if err != nil {
			return nil, err
		}
		out.Ratings[b] = nil
		if has {
			j := rating(rp, false)
			out.Ratings[b] = &j
		}
		fs, err := a.db.FighterStats(id, b)
		if err != nil {
			return nil, err
		}
		out.Fighters[b] = fighterRows(fs)
	}
	return out, nil
}

type jsonSide struct {
	ID       string `json:"id"`
	Name     string `json:"name"`
	Won      bool   `json:"won"`
	Rounds   *int   `json:"rounds"`
	Rating   *int   `json:"rating"`
	Delta    *int   `json:"delta"`
	Fighters []int  `json:"fighters"`
}

type jsonMatch struct {
	ID      int64      `json:"id"`
	Board   string     `json:"board"` // "ranked", "lounge", or "" (a Player Match)
	Started int64      `json:"started"`
	Ended   int64      `json:"ended"`
	Stage   *int       `json:"stage"`
	Sides   []jsonSide `json:"sides"`
}

func (a *API) matches(r *http.Request, _ time.Time) (any, error) {
	q := r.URL.Query()
	id := q.Get("id")
	if r.URL.Path == "/v1/player/matches" && !validID(id) {
		return nil, errBadRequest
	}
	if r.URL.Path == "/v1/matches" {
		id = ""
	}
	var before int64
	if b := q.Get("before"); b != "" {
		var err error
		if before, err = strconv.ParseInt(b, 10, 64); err != nil || before < 1 {
			return nil, errBadRequest
		}
	}
	ms, err := a.db.PublicMatches(id, before, PageSize)
	if err != nil {
		return nil, err
	}
	out := struct {
		Matches []jsonMatch `json:"matches"`
		Next    int64       `json:"next"` // `before` of the next page; 0: no more
	}{[]jsonMatch{}, 0}
	for _, m := range ms {
		j := jsonMatch{ID: m.ID, Board: m.Board, Started: m.Started.Unix(), Ended: m.Ended.Unix(), Sides: []jsonSide{}}
		if m.Stage >= 0 {
			st := m.Stage
			j.Stage = &st
		}
		for _, s := range m.Sides {
			js := jsonSide{ID: s.PID, Name: s.Name, Won: s.Won, Fighters: orEmpty(s.Fighters)}
			if s.Rounds >= 0 {
				n := s.Rounds
				js.Rounds = &n
			}
			if s.Rating != nil && s.Delta != nil {
				after, d := round(*s.Rating), round(*s.Delta)
				js.Rating, js.Delta = &after, &d
			}
			j.Sides = append(j.Sides, js)
		}
		out.Matches = append(out.Matches, j)
	}
	if len(ms) == PageSize {
		out.Next = ms[len(ms)-1].ID
	}
	return out, nil
}

func (a *API) fighters(r *http.Request, _ time.Time) (any, error) {
	b, err := board(r)
	if err != nil {
		return nil, err
	}
	fs, err := a.db.FighterStats("", b)
	if err != nil {
		return nil, err
	}
	return struct {
		Board    string        `json:"board"`
		Fighters []jsonFighter `json:"fighters"`
	}{b, fighterRows(fs)}, nil
}

func (a *API) search(r *http.Request, _ time.Time) (any, error) {
	text := strings.TrimSpace(r.URL.Query().Get("q"))
	if len(text) < 2 || len(text) > 32 {
		return nil, errBadRequest
	}
	found, err := a.db.SearchPlayers(text, 20)
	if err != nil {
		return nil, err
	}
	type row struct {
		ID       string `json:"id"`
		Name     string `json:"name"`
		LastSeen int64  `json:"lastSeen"`
	}
	out := struct {
		Players []row `json:"players"`
	}{[]row{}}
	for _, p := range found {
		out.Players = append(out.Players, row{p.PID, p.Name, p.LastSeen.Unix()})
	}
	return out, nil
}

// records: a board's players by their longest and current run of wins and by their matches, ten each, and its
// matches of the last 30 days by the hour of the day (UTC).
func (a *API) records(r *http.Request, now time.Time) (any, error) {
	b, err := board(r)
	if err != nil {
		return nil, err
	}
	out := struct {
		Board      string       `json:"board"`
		BestStreak []jsonRating `json:"bestStreak"`
		Streak     []jsonRating `json:"streak"`
		Games      []jsonRating `json:"games"`
		Hours      [24]int      `json:"hours"`
	}{Board: b}
	for record, list := range map[string]*[]jsonRating{store.RecordBestStreak: &out.BestStreak, store.RecordStreak: &out.Streak,
		store.RecordGames: &out.Games} {
		rows, err := a.db.TopBy(b, record, 10, now)
		if err != nil {
			return nil, err
		}
		*list = []jsonRating{}
		for _, p := range rows {
			*list = append(*list, rating(p, true))
		}
	}
	if out.Hours, err = a.db.HourlyMatches(b, now.AddDate(0, 0, -30)); err != nil {
		return nil, err
	}
	return out, nil
}

// ---- the lounges

type jsonWho struct {
	ID   string `json:"id,omitempty"` // a player without a public page has none
	Name string `json:"name"`
}

type jsonCabinet struct {
	Number   int         `json:"number"`
	Playing  bool        `json:"playing"`
	Seats    [2]*jsonWho `json:"seats"` // null: free, or a player who is not connected to this server
	Ready    [2]bool     `json:"ready"`
	Stage    int         `json:"stage"` // -1: random
	Queue    int         `json:"queue"`
	Matches  int         `json:"matches"`
	Champion *jsonWho    `json:"champion"`
	Streak   int         `json:"streak"`
}

type jsonLobby struct {
	Lobby   int `json:"lobby"`
	Players int `json:"players"` // in all its lounges
	Lounges int `json:"lounges"`
}

type jsonLounge struct {
	Lobby    int           `json:"lobby"`
	Since    int64         `json:"since"`
	Members  int           `json:"members"`
	Players  []jsonWho     `json:"players"`
	Cabinets []jsonCabinet `json:"cabinets"`
}

// lounge: the open Fighting Lounges - who is in them and what their cabinets do.
func (a *API) lounge(_ *http.Request, _ time.Time) (any, error) {
	l := a.live()
	var ids []uint64
	for _, lg := range l.Lounges {
		for _, p := range lg.Players {
			ids = append(ids, p.SteamID)
		}
	}
	pids, err := a.db.PublicIDs(ids)
	if err != nil {
		return nil, err
	}
	out := struct {
		Players  int          `json:"players"`
		Capacity int          `json:"capacity"` // players one lounge holds
		Lobbies  []jsonLobby  `json:"lobbies"`  // every lobby of the game's list, empty ones too
		Lounges  []jsonLounge `json:"lounges"`
	}{0, l.Capacity, []jsonLobby{}, []jsonLounge{}}
	for n := 1; n <= l.Lobbies; n++ {
		out.Lobbies = append(out.Lobbies, jsonLobby{Lobby: n})
	}
	for _, lg := range l.Lounges {
		out.Players += lg.Members
		if lg.Lobby >= 1 && lg.Lobby <= len(out.Lobbies) {
			out.Lobbies[lg.Lobby-1].Players += lg.Members
			out.Lobbies[lg.Lobby-1].Lounges++
		}
		who := map[uint64]jsonWho{}
		j := jsonLounge{Lobby: lg.Lobby, Since: lg.Since.Unix(), Members: lg.Members, Players: []jsonWho{}, Cabinets: []jsonCabinet{}}
		for _, p := range lg.Players {
			w := jsonWho{ID: pids[p.SteamID], Name: p.Name}
			who[p.SteamID] = w
			j.Players = append(j.Players, w)
		}
		ref := func(id uint64) *jsonWho {
			if w, ok := who[id]; ok {
				return &w
			}
			return nil
		}
		for _, c := range lg.Cabinets {
			j.Cabinets = append(j.Cabinets, jsonCabinet{Number: c.Number, Playing: c.Playing, Seats: [2]*jsonWho{ref(c.Seats[0]), ref(c.Seats[1])},
				Ready: c.Ready, Stage: c.Stage, Queue: c.Queue, Matches: c.Matches, Champion: ref(c.Champion), Streak: c.Streak})
		}
		out.Lounges = append(out.Lounges, j)
	}
	return out, nil
}
