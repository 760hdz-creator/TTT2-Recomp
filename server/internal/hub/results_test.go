package hub

import (
	"encoding/binary"
	"testing"
	"time"

	"ttt2-server/internal/store"
	"ttt2-server/internal/wire"
)

func (cl *client) matchResult(session uint64, outcome, roundsOwn, roundsOpp, stage, flags uint8, own, opp []uint8) {
	cl.send(wire.MatchResult, func(w *wire.Writer) {
		w.U64(session)
		w.U8(outcome)
		w.U8(roundsOwn)
		w.U8(roundsOpp)
		w.U8(stage)
		w.U8(flags)
		w.U8(uint8(len(own)))
		w.Raw(own)
		w.U8(uint8(len(opp)))
		w.Raw(opp)
	})
	cl.sync()
}

// Two games agree on a cabinet match's result: the winner, rounds, stage and fighters are kept and the match is rated
// on the lounge board. A match they disagree on keeps no result.
func TestMatchResult(t *testing.T) {
	withMatchTimes(t, 20*time.Second, 0)
	s, db := startHistory(t)
	flags, a := welcomeFlags(t, s, peerA)
	if flags&128 == 0 {
		t.Fatal("WELCOME must say match results are kept")
	}
	b := s.login(t, peerB, "GUEST B")
	const room = 0x8000000000DD0101
	a.send(wire.SessionPut, func(w *wire.Writer) { w.Blob(makeRecord(room, peerA)) })
	a.sync()

	// match 1: A wins 3-1; B's result comes after A's END closed the match
	a.matchEvent(room, matchStarted, 1, peerB)
	b.matchEvent(room, matchStarted, 1, peerA)
	a.matchResult(room, resultWon, 3, 1, 7, resultLounge, []uint8{10, 11}, []uint8{20, 21})
	a.matchResult(room, resultLost, 0, 3, 7, resultLounge, nil, nil) // said already: ignored
	a.matchEvent(room, matchEnded, 1)
	b.matchResult(room, resultLost, 1, 3, 7, resultLounge, []uint8{20, 158}, []uint8{10, 11})

	// match 2: both say they won
	a.matchEvent(room, matchStarted, 1, peerB)
	b.matchEvent(room, matchStarted, 1, peerA)
	a.matchResult(room, resultWon, 3, 0, 7, 0, []uint8{10}, []uint8{20})
	b.matchResult(room, resultWon, 3, 0, 7, 0, []uint8{20}, []uint8{10})
	a.matchEvent(room, matchEnded, 1)

	// match 3: they agree on the winner, not on the rounds or the stage, and only one calls it a cabinet match
	a.matchEvent(room, matchStarted, 1, peerB)
	b.matchEvent(room, matchStarted, 1, peerA)
	b.matchResult(room, resultWon, 3, 2, 4, resultLounge, []uint8{20}, []uint8{10})
	a.matchResult(room, resultLost, 1, 3, 5, 0, []uint8{10}, []uint8{20})
	b.matchEvent(room, matchEnded, 1) // (a player's match events are limited to a burst of four: A has sent its four)

	ms := history(t, s, db, "")
	if len(ms) != 3 {
		t.Fatalf("%d matches", len(ms))
	}
	won := func(m store.Match, id uint64) int {
		for _, p := range m.Players {
			if p.SteamID == id {
				return p.Won
			}
		}
		return -2
	}
	if m := ms[2]; won(m, peerA) != 1 || won(m, peerB) != 0 {
		t.Fatalf("match 1: %+v", m)
	}
	if m := ms[1]; won(m, peerA) != -1 || won(m, peerB) != -1 {
		t.Fatalf("match 2 (disagreed): %+v", m)
	}
	if m := ms[0]; won(m, peerA) != 0 || won(m, peerB) != 1 {
		t.Fatalf("match 3: %+v", m)
	}

	if n, err := db.RateMatches(time.Now()); err != nil || n != 1 {
		t.Fatalf("rated %d, %v", n, err)
	}
	pub, err := db.PublicMatches("", 0, 10)
	if err != nil || len(pub) != 2 {
		t.Fatalf("%d public matches, %v", len(pub), err)
	}
	if m := pub[1]; m.Board != store.BoardLounge || m.Stage != 7 || len(m.Sides) != 2 || !m.Sides[0].Won || m.Sides[0].Rounds != 3 ||
		m.Sides[1].Rounds != 1 || m.Sides[0].Delta == nil || len(m.Sides[1].Fighters) != 2 || m.Sides[1].Fighters[1] != 158 {
		t.Fatalf("match 1 as the pages show it: %+v", m)
	}
	if m := pub[0]; m.Board != "" || m.Stage != -1 || m.Sides[0].Rounds != -1 || m.Sides[0].Delta != nil || !m.Sides[0].Won || m.Sides[1].Won || m.Sides[0].Name != "GUEST B" {
		t.Fatalf("match 3 as the pages show it: %+v", m)
	}
}

func TestMatchResultMalformed(t *testing.T) {
	s, _ := startHistory(t)
	for i, body := range [][]byte{
		{}, // nothing
		{1, 0, 0, 0, 0, 0, 0, 0, 3, 0, 0, 0, 0, 0, 0},          // outcome 3
		{1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 2, 0, 0},          // unknown flag
		{1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 3, 1, 2, 3, 0}, // three fighters
		{1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 9},       // bytes left over
		{0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0},          // session 0
	} {
		cl := s.login(t, 0x0110000100000E00+uint64(i), "BAD")
		cl.send(wire.MatchResult, func(w *wire.Writer) { w.Raw(body) })
		for {
			typ, r := cl.next()
			if typ == wire.Error {
				if code := binary.LittleEndian.Uint32(r.B); code != wire.ErrMalformed {
					t.Fatalf("case %d: error %d", i, code)
				}
				break
			}
		}
	}
}
