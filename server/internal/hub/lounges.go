package hub

import (
	"errors"
	"sort"
	"time"

	"ttt2-server/internal/wire"
)

// Fighting Lounges (PROTOCOL.md "Lounges"). The game that hosts a lounge says who is in it and what its cabinets do
// (LOUNGE_STATE), so a site can show it. Nothing is stored: a lounge is forgotten when its host says it closed,
// leaves the server, or stays silent. The server sees no lounge traffic, so this is the host's word - what the
// public sees of it is limited to players who are connected here, by the names this server knows them by.

const (
	loungeMaxMembers  = 32
	loungeMaxCabinets = 20
	loungeSilence     = 90 * time.Second // a host says its lounge again at least every 30 s

	// LoungeLobbies is how many lobbies the game's lobby list has: each lounge is in one of them, LoungeCapacity
	// players at most. The lobby is a context of the lounge's session record (the game's kLobbyContext); a lounge
	// without it (a game from before the lobbies, or a record not published yet) is in lobby 1.
	LoungeLobbies      = 5
	LoungeCapacity     = loungeMaxMembers
	loungeLobbyContext = 0x7E5E0011
)

// LoungeCabinet is one cabinet that is not idle.
type LoungeCabinet struct {
	Number   int       // 1..20
	Playing  bool      // a match runs
	Seats    [2]uint64 // 0: free
	Ready    [2]bool
	Stage    int // -1: random
	Queue    int // players waiting
	Matches  int // matches played here
	Champion uint64
	Streak   int // the champion's wins in a row here
}

// LoungePlayer is a member of a lounge who is connected to this server.
type LoungePlayer struct {
	Peer uint64
	Name string
}

// Lounge is one lounge as its host last said it.
type Lounge struct {
	ID       uint64
	Host     uint64
	Lobby    int // 1..LoungeLobbies
	Since    time.Time
	Members  int            // all of them, connected here or not
	Players  []LoungePlayer // the ones connected here (Cabinets name only these)
	Cabinets []LoungeCabinet
}

type loungeState struct {
	id       uint64
	since    time.Time
	heard    time.Time
	members  []uint64
	cabinets []LoungeCabinet
}

// readLoungeState reads a LOUNGE_STATE: u64 lounge id, u8 member count (0: the lounge closed) + u64 members, u8
// cabinet count + (u8 number 0..19, u8 flags: bit 0 playing, bit 1 and 2 seat 1 and 2 ready; u64 seat 1, u64 seat 2,
// u8 stage (0xFF random), u8 queue, u32 matches, u64 champion, u8 streak).
func readLoungeState(r *wire.Reader) (loungeState, error) {
	bad := errors.New("bad LOUNGE_STATE")
	s := loungeState{id: r.U64()}
	n := int(r.U8())
	if r.Err() != nil || s.id == 0 || n > loungeMaxMembers {
		return s, bad
	}
	in := map[uint64]bool{}
	for i := 0; i < n; i++ {
		id := r.U64()
		if id == 0 || in[id] {
			return s, bad
		}
		in[id] = true
		s.members = append(s.members, id)
	}
	n = int(r.U8())
	if r.Err() != nil || n > loungeMaxCabinets {
		return s, bad
	}
	seen := map[int]bool{}
	for i := 0; i < n; i++ {
		number, flags := int(r.U8()), r.U8()
		c := LoungeCabinet{Number: number + 1, Playing: flags&1 != 0, Ready: [2]bool{flags&2 != 0, flags&4 != 0}}
		c.Seats = [2]uint64{r.U64(), r.U64()}
		stage := r.U8()
		c.Stage = int(stage)
		if stage == 0xFF {
			c.Stage = -1
		}
		c.Queue, c.Matches, c.Champion, c.Streak = int(r.U8()), int(r.U32()), r.U64(), int(r.U8())
		if r.Err() != nil || number >= loungeMaxCabinets || seen[number] || flags > 7 || c.Queue > loungeMaxMembers {
			return s, bad
		}
		seen[number] = true
		// a cabinet names members only
		for k, id := range c.Seats {
			if id != 0 && !in[id] {
				c.Seats[k] = 0
			}
		}
		if !in[c.Champion] {
			c.Champion, c.Streak = 0, 0
		}
		s.cabinets = append(s.cabinets, c)
	}
	if r.Err() != nil || len(r.B) != 0 {
		return s, bad
	}
	return s, nil
}

// loungeSaid: LOUNGE_STATE from p - its lounge (one per game), or its end.
func (h *Hub) loungeSaid(p *Player, s loungeState, now time.Time) {
	h.mu.Lock()
	defer h.mu.Unlock()
	if h.players[p.Peer] != p {
		return
	}
	own := false
	for _, id := range s.members {
		own = own || id == p.Peer
	}
	if !own { // closed (no members), or a state that does not hold its own host
		delete(h.lounges, p.Peer)
		return
	}
	s.since, s.heard = now, now
	if old := h.lounges[p.Peer]; old != nil && old.id == s.id {
		s.since = old.since
	}
	h.lounges[p.Peer] = &s
}

// lobbyLocked is the lobby of host's lounge id (h.mu held).
func (h *Hub) lobbyLocked(id, host uint64) int {
	if s := h.sessions[id]; s != nil && s.host.Peer == host {
		if v := s.contexts[loungeLobbyContext]; v >= 1 && v <= LoungeLobbies {
			return int(v)
		}
	}
	return 1
}

// Lounges lists the lounges that are open now, by lobby, the fullest first.
func (h *Hub) Lounges() []Lounge {
	now := time.Now()
	h.mu.Lock()
	defer h.mu.Unlock()
	var out []Lounge
	claimed := map[uint64]bool{} // a player is shown in one lounge
	hosts := make([]uint64, 0, len(h.lounges))
	for host, s := range h.lounges {
		if now.Sub(s.heard) > loungeSilence {
			delete(h.lounges, host)
			continue
		}
		hosts = append(hosts, host)
	}
	lobby := make(map[uint64]int, len(hosts))
	for _, host := range hosts {
		lobby[host] = h.lobbyLocked(h.lounges[host].id, host)
	}
	sort.Slice(hosts, func(a, b int) bool {
		x, y := h.lounges[hosts[a]], h.lounges[hosts[b]]
		if lobby[hosts[a]] != lobby[hosts[b]] {
			return lobby[hosts[a]] < lobby[hosts[b]]
		}
		if len(x.members) != len(y.members) {
			return len(x.members) > len(y.members)
		}
		return x.id < y.id
	})
	for _, host := range hosts {
		s := h.lounges[host]
		l := Lounge{ID: s.id, Host: host, Lobby: lobby[host], Since: s.since, Members: len(s.members)}
		here := map[uint64]bool{}
		for _, id := range s.members {
			if p := h.players[id]; p != nil && !claimed[id] {
				claimed[id], here[id] = true, true
				l.Players = append(l.Players, LoungePlayer{Peer: id, Name: p.Name})
			}
		}
		for _, c := range s.cabinets {
			for k, id := range c.Seats {
				if !here[id] {
					c.Seats[k] = 0
				}
			}
			if !here[c.Champion] {
				c.Champion, c.Streak = 0, 0
			}
			l.Cabinets = append(l.Cabinets, c)
		}
		sort.Slice(l.Cabinets, func(a, b int) bool { return l.Cabinets[a].Number < l.Cabinets[b].Number })
		out = append(out, l)
	}
	return out
}
