package glicko

import (
	"math"
	"testing"
)

// The paper's example: 1500 / 200 / 0.06 plays 1400/30 (win), 1550/100 (loss), 1700/300 (loss) in one period and
// ends at 1464.06 / 151.52 / 0.05999. One game at a time gives other numbers, so the example is checked through the
// same steps over the three games at once.
func TestPaperExample(t *testing.T) {
	type game struct {
		r, rd, s float64
	}
	games := []game{{1400, 30, 1}, {1550, 100, 0}, {1700, 300, 0}}
	mu, phi := 0.0, 200/scale
	var vInv, sum float64
	for _, x := range games {
		mu2, phi2 := (x.r-1500)/scale, x.rd/scale
		g := 1 / math.Sqrt(1+3*phi2*phi2/(math.Pi*math.Pi))
		e := 1 / (1 + math.Exp(-g*(mu-mu2)))
		vInv += g * g * e * (1 - e)
		sum += g * (x.s - e)
	}
	v := 1 / vInv
	vol := newVol(phi, v, v*sum, 0.06)
	if math.Abs(vol-0.05999) > 0.00001 {
		t.Fatalf("volatility %.6f, the paper has 0.05999", vol)
	}
	star := math.Sqrt(phi*phi + vol*vol)
	phi = 1 / math.Sqrt(1/(star*star)+1/v)
	mu += phi * phi * sum
	if r, rd := mu*scale+1500, phi*scale; math.Abs(r-1464.06) > 0.01 || math.Abs(rd-151.52) > 0.01 {
		t.Fatalf("rating %.2f / %.2f, the paper has 1464.06 / 151.52", r, rd)
	}
}

func TestPlay(t *testing.T) {
	a, b := New(), New()
	won, lost := Play(a, b, 1, 0), Play(b, a, 0, 0)
	if won.Rating <= 1500 || lost.Rating >= 1500 || math.Abs((won.Rating-1500)-(1500-lost.Rating)) > 1e-6 {
		t.Fatalf("two new players: %.1f and %.1f", won.Rating, lost.Rating)
	}
	if won.Deviation >= StartDeviation || !won.Provisional() {
		t.Fatalf("after one game: deviation %.1f", won.Deviation)
	}
	// an upset moves more than the expected result
	strong, weak := Rating{1900, 60, 0.06}, Rating{1500, 60, 0.06}
	if up, exp := Play(weak, strong, 1, 1).Rating-1500, Play(strong, weak, 1, 1).Rating-1900; up <= exp || exp <= 0 {
		t.Fatalf("upset +%.1f, expected win +%.1f", up, exp)
	}
	// many games: the deviation settles, and never below the floor
	r := New()
	for i := 0; i < 500; i++ {
		r = Play(r, Rating{1500, 60, 0.06}, float64(i%2), 0.01)
	}
	if r.Provisional() || r.Deviation < MinDeviation || math.Abs(r.Rating-1500) > 120 {
		t.Fatalf("after 500 even games: %+v", r)
	}
	// time away: less sure, same rating, never past a new player's
	if aged := r.Aged(365); aged.Rating != r.Rating || aged.Deviation <= r.Deviation {
		t.Fatalf("a year away: %+v from %+v", aged, r)
	}
	if aged := r.Aged(36500); aged.Deviation != MaxDeviation {
		t.Fatalf("a century away: %+v", aged)
	}
	for _, x := range []Rating{won, lost, r} {
		if math.IsNaN(x.Rating) || math.IsNaN(x.Deviation) || math.IsNaN(x.Vol) || x.Vol > maxVol {
			t.Fatalf("bad rating %+v", x)
		}
	}
}
