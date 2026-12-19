package hub

import (
	"errors"
	"time"

	"ttt2-server/internal/store"
	"ttt2-server/internal/wire"
)

// Match results (PROTOCOL.md "Match results"). At the end of a match each game says how it went (MATCH_RESULT: who
// won, the rounds, its fighters and the opponent's, the stage). The server sees no match traffic, so a result is
// kept only when the two games of a match of two PCs say the same winner - one modified game can spoil its own
// match's result, never write one. What is kept: the winner; the rounds and the stage when both said the same; each
// PC's fighters as its own game named them. The ratings come from the kept results (internal/store/ratings.go).

const (
	resultNone  = 0 // no winner (a draw, or the game does not know)
	resultWon   = 1 // the sender's PC won
	resultLost  = 2 // the other PC won
	resultNoVal = 0xFF

	resultLounge = 1 // flags: a Fighting Lounge cabinet match

	// matchResultGrace: a closed match still takes its results this long (the other game's END came first).
	matchResultGrace = 2 * time.Minute
)

type matchResultFrame struct {
	session              uint64
	outcome              uint8
	roundsOwn, roundsOpp uint8 // resultNoVal: not known
	stage                uint8 // resultNoVal: not known
	flags                uint8
	own, opp             []int // fighters
}

// readMatchResult reads a MATCH_RESULT: u64 session, u8 outcome, u8 rounds (own), u8 rounds (the other PC's), u8
// stage, u8 flags, u8 count + u8 fighters (own), u8 count + u8 fighters (the other PC's).
func readMatchResult(r *wire.Reader) (matchResultFrame, error) {
	f := matchResultFrame{session: r.U64(), outcome: r.U8(), roundsOwn: r.U8(), roundsOpp: r.U8(), stage: r.U8(), flags: r.U8()}
	for _, list := range []*[]int{&f.own, &f.opp} {
		n := int(r.U8())
		if r.Err() != nil || n > store.MaxFighters {
			return f, errors.New("bad MATCH_RESULT")
		}
		for i := 0; i < n; i++ {
			*list = append(*list, int(r.U8()))
		}
	}
	if r.Err() != nil || len(r.B) != 0 || f.session == 0 || f.outcome > resultLost || f.flags&^resultLounge != 0 {
		return f, errors.New("bad MATCH_RESULT")
	}
	return f, nil
}

// matchResult: MATCH_RESULT - kept with the sender's match of that session (open, or closed a moment ago); when both
// PCs of the match have said theirs, the result is decided.
func (h *Hub) matchResult(p *Player, f matchResultFrame, now time.Time) {
	ms := &h.matches
	ms.mu.Lock()
	defer ms.mu.Unlock()
	in := func(m *openMatch) bool {
		if m == nil {
			return false
		}
		_, ok := m.players[p.Peer]
		return ok
	}
	said := func(m *openMatch) bool {
		_, ok := m.results[p.Peer]
		return ok
	}
	m, closed := ms.bySession[f.session], ms.closed[f.session]
	switch {
	case in(m) && !(now.Sub(m.started) < matchShortest && in(closed) && !said(closed)):
		// the session's open match (a young one only when the match before it has the sender's result already: a
		// result just after a new match began is the previous match's, as an END is)
	case in(closed):
		m = closed
	default:
		return
	}
	if m.decided || said(m) {
		return
	}
	if m.results == nil {
		m.results = map[uint64]matchResultFrame{}
	}
	m.results[p.Peer] = f
	if len(m.players) != 2 || len(m.results) != 2 {
		return
	}
	m.decided = true
	var other uint64
	for id := range m.players {
		if id != p.Peer {
			other = id
		}
	}
	a, b := f, m.results[other]
	if a.outcome == resultNone || b.outcome == resultNone || a.outcome == b.outcome {
		if a.outcome != resultNone || b.outcome != resultNone {
			h.log.Printf("match %016X: the games disagree on the winner (%d / %d): no result kept", m.session, a.outcome, b.outcome)
		}
		return
	}
	rounds := func(own, opp uint8) (int, int) {
		if own == resultNoVal || opp == resultNoVal {
			return -1, -1
		}
		return int(own), int(opp)
	}
	ra, rb := rounds(a.roundsOwn, a.roundsOpp)
	if xb, xa := rounds(b.roundsOwn, b.roundsOpp); xa != ra || xb != rb {
		ra, rb = -1, -1
	}
	stage := -1
	if a.stage == b.stage && a.stage != resultNoVal {
		stage = int(a.stage)
	}
	lounge := a.flags&b.flags&resultLounge != 0
	sides := []store.MatchSide{
		{SteamID: p.Peer, Won: a.outcome == resultWon, Rounds: ra, Fighters: a.own},
		{SteamID: other, Won: b.outcome == resultWon, Rounds: rb, Fighters: b.own},
	}
	row := m.row
	h.queueMatchWrite(func(db MatchStore) error {
		if row.id == 0 {
			return nil
		}
		return db.SetMatchResult(row.id, stage, lounge, sides)
	})
}

// rateMatches rates the matches whose results are in (from the sweeper).
func (h *Hub) rateMatches(now time.Time) {
	h.matches.mu.Lock()
	h.queueMatchWrite(func(db MatchStore) error {
		n, err := db.RateMatches(now)
		if n > 0 {
			h.log.Printf("ratings: %d matches rated", n)
		}
		return err
	})
	h.matches.mu.Unlock()
}
