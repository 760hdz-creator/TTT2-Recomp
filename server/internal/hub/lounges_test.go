package hub

import (
	"testing"
	"time"

	"ttt2-server/internal/wire"
)

type testCabinet struct {
	number, flags uint8
	seats         [2]uint64
	stage, queue  uint8
	matches       uint32
	champion      uint64
	streak        uint8
}

func (cl *client) loungeState(id uint64, members []uint64, cabinets []testCabinet) {
	cl.send(wire.LoungeState, func(w *wire.Writer) {
		w.U64(id)
		w.U8(uint8(len(members)))
		for _, m := range members {
			w.U64(m)
		}
		w.U8(uint8(len(cabinets)))
		for _, c := range cabinets {
			w.U8(c.number)
			w.U8(c.flags)
			w.U64(c.seats[0])
			w.U64(c.seats[1])
			w.U8(c.stage)
			w.U8(c.queue)
			w.U32(c.matches)
			w.U64(c.champion)
			w.U8(c.streak)
		}
	})
	cl.sync()
}

// A host says its lounge: it is listed with the members that are connected here, a seat of anyone else is shown
// free, and the lounge goes when the host says it closed or leaves the server.
func TestLoungeState(t *testing.T) {
	s, _ := startHistory(t)
	a := s.login(t, peerA, "HOST A")
	b := s.login(t, peerB, "GUEST B")
	const lounge, stranger = 0x1234567890ABCDEF, uint64(0x7777)

	if got := s.h.Lounges(); len(got) != 0 {
		t.Fatalf("lounges before any: %+v", got)
	}
	a.loungeState(lounge, []uint64{peerA, peerB, stranger}, []testCabinet{
		{number: 4, flags: 1 | 2, seats: [2]uint64{peerB, stranger}, stage: 0xFF, queue: 1, matches: 3, champion: peerB, streak: 2},
		{number: 0, seats: [2]uint64{peerA, 0x9999}, stage: 8},
	})
	got := s.h.Lounges()
	if len(got) != 1 || got[0].ID != lounge || got[0].Host != peerA || got[0].Members != 3 || len(got[0].Players) != 2 ||
		got[0].Players[0].Name != "HOST A" || got[0].Players[1].Name != "GUEST B" || len(got[0].Cabinets) != 2 {
		t.Fatalf("lounges: %+v", got)
	}
	first, fifth := got[0].Cabinets[0], got[0].Cabinets[1]
	if first.Number != 1 || first.Playing || first.Seats != [2]uint64{peerA, 0} || first.Stage != 8 || first.Champion != 0 {
		t.Fatalf("cabinet 1: %+v", first)
	}
	if fifth.Number != 5 || !fifth.Playing || fifth.Seats != [2]uint64{peerB, 0} || fifth.Ready != [2]bool{true, false} ||
		fifth.Stage != -1 || fifth.Queue != 1 || fifth.Matches != 3 || fifth.Champion != peerB || fifth.Streak != 2 {
		t.Fatalf("cabinet 5: %+v", fifth)
	}
	since := got[0].Since

	// the same lounge said again keeps its start; a guest's word about a lounge without itself is nothing
	time.Sleep(20 * time.Millisecond)
	a.loungeState(lounge, []uint64{peerA, peerB}, nil)
	b.loungeState(0x42, []uint64{peerA}, nil)
	if got = s.h.Lounges(); len(got) != 1 || !got[0].Since.Equal(since) || got[0].Members != 2 || len(got[0].Cabinets) != 0 {
		t.Fatalf("lounges after the second state: %+v", got)
	}

	// a second lounge with a player of the first: that player is shown once
	b.loungeState(0x43, []uint64{peerB}, nil)
	if got = s.h.Lounges(); len(got) != 2 || len(got[0].Players) != 2 || len(got[1].Players) != 0 || got[1].Members != 1 {
		t.Fatalf("two lounges: %+v", got)
	}
	b.loungeState(0x43, nil, nil) // closed
	if got = s.h.Lounges(); len(got) != 1 {
		t.Fatalf("after B closed its lounge: %+v", got)
	}

	// the host leaves the server
	a.c.Close()
	deadline := time.Now().Add(5 * time.Second)
	for len(s.h.Lounges()) != 0 {
		if time.Now().After(deadline) {
			t.Fatalf("the lounge stayed after its host left: %+v", s.h.Lounges())
		}
		time.Sleep(10 * time.Millisecond)
	}
}

// A malformed LOUNGE_STATE drops the sender.
func TestLoungeStateMalformed(t *testing.T) {
	for name, bad := range map[string]func(w *wire.Writer){
		"no id":            func(w *wire.Writer) { w.U64(0); w.U8(0); w.U8(0) },
		"too many members": func(w *wire.Writer) { w.U64(1); w.U8(33) },
		"a member twice":   func(w *wire.Writer) { w.U64(1); w.U8(2); w.U64(peerA); w.U64(peerA); w.U8(0) },
		"cabinet 21": func(w *wire.Writer) {
			w.U64(1)
			w.U8(1)
			w.U64(peerA)
			w.U8(1)
			w.U8(20)
			w.U8(0)
			w.Raw(make([]byte, 31))
		},
		"trailing bytes": func(w *wire.Writer) { w.U64(1); w.U8(0); w.U8(0); w.U8(9) },
	} {
		t.Run(name, func(t *testing.T) {
			s, _ := startHistory(t)
			a := s.login(t, peerA, "HOST A")
			a.send(wire.LoungeState, bad)
			if !closedSoon(a.c, 3*time.Second) {
				t.Fatal("the server kept the connection")
			}
		})
	}
}

// loungeRecord is a session record of a lounge in a lobby (the game's context 7E5E0011).
func loungeRecord(id, host uint64, lobby uint32) []byte {
	rec := makeRecord(id, host)
	var w wire.Writer
	w.Raw(rec[:len(rec)-12]) // up to the contexts' count
	w.U32(1)
	w.U32(loungeLobbyContext)
	w.U32(lobby)
	w.Raw(rec[len(rec)-8:])
	return w.B
}

// A lounge is in the lobby its session record names; without a record, or with a lobby the list does not have, in
// lobby 1. Lounges are listed by lobby.
func TestLoungeLobby(t *testing.T) {
	s, _ := startHistory(t)
	a := s.login(t, peerA, "HOST A")
	b := s.login(t, peerB, "HOST B")
	const first, second = 0x8000000000000A01, 0x8000000000000B02
	a.send(wire.SessionPut, func(w *wire.Writer) { w.Blob(loungeRecord(first, peerA, 4)) })
	a.sync()
	a.loungeState(first, []uint64{peerA}, nil)
	b.loungeState(second, []uint64{peerB}, nil) // no record yet
	a.sync()
	b.sync()
	got := s.h.Lounges()
	if len(got) != 2 || got[0].ID != second || got[0].Lobby != 1 || got[1].ID != first || got[1].Lobby != 4 {
		t.Fatalf("lounges: %+v", got)
	}
	b.send(wire.SessionPut, func(w *wire.Writer) { w.Blob(loungeRecord(second, peerB, 9)) })
	b.sync()
	if got = s.h.Lounges(); len(got) != 2 || got[0].ID != second || got[0].Lobby != 1 {
		t.Fatalf("a lobby the list does not have: %+v", got)
	}
	b.send(wire.SessionPut, func(w *wire.Writer) { w.Blob(loungeRecord(second, peerB, 5)) })
	b.sync()
	if got = s.h.Lounges(); len(got) != 2 || got[0].ID != first || got[1].ID != second || got[1].Lobby != 5 {
		t.Fatalf("after the record: %+v", got)
	}
}
