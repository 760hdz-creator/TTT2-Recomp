package api

import (
	"encoding/json"
	"io"
	"log"
	"net/http"
	"net/http/httptest"
	"path/filepath"
	"strings"
	"testing"
	"time"

	"ttt2-server/internal/store"
)

func get(t *testing.T, a *API, url string) (int, map[string]any, string) {
	t.Helper()
	w := httptest.NewRecorder()
	r := httptest.NewRequest(http.MethodGet, url, nil)
	r.RemoteAddr = "203.0.113.9:1234"
	a.ServeHTTP(w, r)
	body := w.Body.String()
	var v map[string]any
	if err := json.Unmarshal([]byte(body), &v); err != nil {
		t.Fatalf("%s: not JSON: %q", url, body)
	}
	return w.Code, v, body
}

func TestAPI(t *testing.T) {
	db, err := store.Open(filepath.Join(t.TempDir(), "server.db"))
	if err != nil {
		t.Fatal(err)
	}
	defer db.Close()
	const steamA, steamB = uint64(76561198000000001), uint64(76561198000000002)
	if err := db.PlayerSeen(steamA, "ALPHA", true, time.Now()); err != nil {
		t.Fatal(err)
	}
	if err := db.PlayerSeen(steamB, "BRAVO", true, time.Now()); err != nil {
		t.Fatal(err)
	}
	t0 := time.Now().Add(-3 * time.Hour)
	for i := 0; i < 24; i++ {
		start := t0.Add(time.Duration(i) * 4 * time.Minute)
		id, err := db.OpenMatch(uint64(100+i), store.KindPlayer, start)
		if err != nil {
			t.Fatal(err)
		}
		db.AddMatchPlayer(id, steamA, "ALPHA", 1, true)
		db.AddMatchPlayer(id, steamB, "BRAVO", 1, true)
		aWon := i%4 != 0
		db.SetMatchResult(id, 3, true, []store.MatchSide{{SteamID: steamA, Won: aWon, Rounds: 3, Fighters: []int{1, 2}},
			{SteamID: steamB, Won: !aWon, Rounds: 2, Fighters: []int{7}}})
		db.EndMatch(id, start.Add(3*time.Minute), "ended")
	}
	if n, err := db.RateMatches(time.Now()); err != nil || n != 24 {
		t.Fatalf("rated %d, %v", n, err)
	}
	now := time.Now()
	a := New(db, func() Live {
		return Live{Name: "TEST SERVER", Region: "eu", Online: 5, InMatches: 2, Lobbies: 5, Capacity: 32, Lounges: []Lounge{{Lobby: 3, Since: now, Members: 3,
			Players:  []LoungePlayer{{steamA, "ALPHA"}, {777, "NEW PLAYER"}},
			Cabinets: []LoungeCabinet{{Number: 5, Stage: -1, Queue: 1, Matches: 3, Streak: 2, Playing: true, Seats: [2]uint64{steamA, 0}, Champion: steamA}}}}}
	}, log.New(io.Discard, "", 0))
	a.now = func() time.Time { return now }

	code, v, body := get(t, a, "/v1/home")
	if code != 200 || v["server"] != "TEST SERVER" || v["online"].(float64) != 5 ||
		v["boards"].(map[string]any)["lounge"].(map[string]any)["matches"].(float64) != 24 {
		t.Fatalf("home %d %s", code, body)
	}
	code, v, body = get(t, a, "/v1/leaderboard?board=lounge")
	rows, _ := v["players"].([]any)
	if code != 200 || len(rows) != 2 || v["total"].(float64) != 2 {
		t.Fatalf("leaderboard %d %s", code, body)
	}
	first := rows[0].(map[string]any)
	id := first["id"].(string)
	if first["name"] != "ALPHA" || first["rank"].(float64) != 1 || first["wins"].(float64) != 18 || first["losses"].(float64) != 6 ||
		first["winRate"].(float64) != 75 || len(id) != 13 {
		t.Fatalf("first row %s", body)
	}
	// the lounge: a player with a public page by its id, one without by name only, never a Steam ID
	code, v, body = get(t, a, "/v1/lounge")
	lounges, _ := v["lounges"].([]any)
	if code != 200 || v["players"].(float64) != 3 || len(lounges) != 1 || strings.Contains(body, "7656119") {
		t.Fatalf("lounge %d %s", code, body)
	}
	lg := lounges[0].(map[string]any)
	lobbies, _ := v["lobbies"].([]any)
	if len(lobbies) != 5 || v["capacity"].(float64) != 32 || lg["lobby"].(float64) != 3 ||
		lobbies[2].(map[string]any)["players"].(float64) != 3 || lobbies[2].(map[string]any)["lounges"].(float64) != 1 ||
		lobbies[0].(map[string]any)["players"].(float64) != 0 {
		t.Fatalf("lobbies %s", body)
	}
	in := lg["players"].([]any)
	cab := lg["cabinets"].([]any)[0].(map[string]any)
	seats := cab["seats"].([]any)
	if len(in) != 2 || in[0].(map[string]any)["id"] != id || in[1].(map[string]any)["name"] != "NEW PLAYER" || in[1].(map[string]any)["id"] != nil ||
		cab["number"].(float64) != 5 || cab["playing"] != true || cab["stage"].(float64) != -1 || seats[0].(map[string]any)["id"] != id || seats[1] != nil ||
		cab["champion"].(map[string]any)["name"] != "ALPHA" || cab["streak"].(float64) != 2 {
		t.Fatalf("lounge %s", body)
	}
	if _, v, _ = get(t, a, "/v1/home"); v["inLounge"].(float64) != 3 {
		t.Fatalf("home: inLounge %v", v["inLounge"])
	}
	if strings.Contains(body, "7656119") {
		t.Fatalf("a Steam ID in %s", body)
	}
	if code, v, body = get(t, a, "/v1/leaderboard"); code != 200 || len(v["players"].([]any)) != 0 {
		t.Fatalf("ranked board %d %s", code, body)
	}
	code, v, body = get(t, a, "/v1/player?id="+id)
	if code != 200 || v["name"] != "ALPHA" || v["ratings"].(map[string]any)["ranked"] != nil ||
		v["ratings"].(map[string]any)["lounge"].(map[string]any)["games"].(float64) != 24 ||
		len(v["fighters"].(map[string]any)["lounge"].([]any)) != 2 || strings.Contains(body, "7656119") {
		t.Fatalf("player %d %s", code, body)
	}
	code, v, body = get(t, a, "/v1/player/matches?id="+id)
	ms := v["matches"].([]any)
	if code != 200 || len(ms) != 24 || v["next"].(float64) != 0 || strings.Contains(body, "7656119") {
		t.Fatalf("player matches %d %s", code, body)
	}
	m := ms[0].(map[string]any)
	side := m["sides"].([]any)[0].(map[string]any)
	if m["board"] != "lounge" || m["stage"].(float64) != 3 || side["id"] != id || side["won"] != true || side["rounds"].(float64) != 3 ||
		side["delta"].(float64) <= 0 || len(side["fighters"].([]any)) != 2 {
		t.Fatalf("newest match %s", body)
	}
	if code, v, _ = get(t, a, "/v1/matches?before=3"); code != 200 || len(v["matches"].([]any)) != 2 {
		t.Fatalf("matches before 3: %d %v", code, v)
	}
	if code, v, body = get(t, a, "/v1/fighters?board=lounge"); code != 200 || len(v["fighters"].([]any)) != 3 {
		t.Fatalf("fighters %d %s", code, body)
	}
	if code, v, body = get(t, a, "/v1/search?q=rav"); code != 200 || len(v["players"].([]any)) != 1 ||
		v["players"].([]any)[0].(map[string]any)["name"] != "BRAVO" {
		t.Fatalf("search %d %s", code, body)
	}
	code, v, body = get(t, a, "/v1/records?board=lounge")
	best := v["bestStreak"].([]any)
	hours := 0.0
	for _, n := range v["hours"].([]any) {
		hours += n.(float64)
	}
	if code != 200 || len(best) != 2 || best[0].(map[string]any)["name"] != "ALPHA" || best[0].(map[string]any)["bestStreak"].(float64) != 3 ||
		len(v["games"].([]any)) != 2 || len(v["streak"].([]any)) != 1 || hours != 24 {
		t.Fatalf("records %d %s", code, body)
	}
	for url, want := range map[string]int{
		"/v1/player?id=nobodynobody1": 400, // not base32
		"/v1/player?id=aaaaaaaaaaaaa": 404,
		"/v1/player":                  400,
		"/v1/leaderboard?board=x":     400,
		"/v1/leaderboard?page=0":      400,
		"/v1/search?q=a":              400,
		"/v1/matches?before=x":        400,
		"/v1/nothing":                 404,
		"/":                           404,
	} {
		if code, _, body := get(t, a, url); code != want {
			t.Fatalf("%s: %d %s, want %d", url, code, body, want)
		}
	}
	// answers are kept: a change shows only after the time is up
	db.PlayerSeen(steamA, "RENAMED", true, time.Now())
	if _, v, _ = get(t, a, "/v1/player?id="+id); v["name"] != "ALPHA" {
		t.Fatalf("not kept: %v", v["name"])
	}
	now = now.Add(keep + time.Second)
	if _, v, _ = get(t, a, "/v1/player?id="+id); v["name"] != "RENAMED" {
		t.Fatalf("kept too long: %v", v["name"])
	}
	// POST is refused, and an address that asks too much waits
	w := httptest.NewRecorder()
	a.ServeHTTP(w, httptest.NewRequest(http.MethodPost, "/v1/home", nil))
	if w.Code != http.StatusMethodNotAllowed {
		t.Fatalf("POST: %d", w.Code)
	}
	limited := 0
	for i := 0; i < 60; i++ {
		if code, _, _ := get(t, a, "/v1/home"); code == http.StatusTooManyRequests {
			limited++
		}
	}
	if limited < 20 {
		t.Fatalf("%d of 60 requests in one moment refused", limited)
	}
}
