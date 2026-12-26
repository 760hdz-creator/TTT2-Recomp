// Package glicko is the Glicko-2 rating system (Glickman, "Example of the Glicko-2 system", 2013), applied one
// game at a time: both players are rated from each other's rating before the game, and a rating's deviation grows
// with the time since the player's last game instead of once per rating period.
package glicko

import "math"

const (
	// A new player.
	StartRating    = 1500.0
	StartDeviation = 350.0
	StartVol       = 0.06

	// MinDeviation / MaxDeviation bound a rating's deviation: never so sure that a rating stops moving, never less
	// sure than of a new player.
	MinDeviation = 45.0
	MaxDeviation = 350.0
	// ProvisionalDeviation: above it a rating is too unsure to rank (a new player's first games).
	ProvisionalDeviation = 110.0

	scale  = 173.7178 // Glicko to Glicko-2
	tau    = 0.5      // how fast a volatility changes
	maxVol = 0.1
	// PeriodsPerDay: how much of a rating period a day without a game is. With it a deviation of 60 is back at
	// ProvisionalDeviation after about a year away.
	PeriodsPerDay = 0.21436
)

// Rating is a player's rating, how sure it is (the deviation: smaller is surer) and its volatility.
type Rating struct {
	Rating, Deviation, Vol float64
}

// New is a new player's rating.
func New() Rating { return Rating{StartRating, StartDeviation, StartVol} }

// Provisional: too unsure to rank.
func (r Rating) Provisional() bool { return r.Deviation > ProvisionalDeviation }

// Aged is the rating after `days` without a game: the same rating, less sure.
func (r Rating) Aged(days float64) Rating {
	if days <= 0 {
		return r
	}
	phi := r.Deviation / scale
	r.Deviation = clampDeviation(math.Sqrt(phi*phi+days*PeriodsPerDay*r.Vol*r.Vol) * scale)
	return r
}

// Play is the player's rating after a game against `other` (as it was before the game): score 1 won, 0.5 drew, 0
// lost; days: since the player's last game (0 for the first).
func Play(player, other Rating, score, days float64) Rating {
	mu, phi := (player.Rating-StartRating)/scale, player.Deviation/scale
	mu2, phi2 := (other.Rating-StartRating)/scale, other.Deviation/scale
	g := 1 / math.Sqrt(1+3*phi2*phi2/(math.Pi*math.Pi))
	e := 1 / (1 + math.Exp(-g*(mu-mu2)))
	v := 1 / (g * g * e * (1 - e))
	delta := v * g * (score - e)
	vol := newVol(phi, v, delta, player.Vol)
	elapsed := 1.0 // a first game: one period, as the paper's
	if days > 0 {
		elapsed = days * PeriodsPerDay
	}
	star := math.Sqrt(phi*phi + elapsed*vol*vol)
	phi = 1 / math.Sqrt(1/(star*star)+1/v)
	mu += phi * phi * g * (score - e)
	return Rating{mu*scale + StartRating, clampDeviation(phi * scale), vol}
}

// newVol: the paper's step 5 (the Illinois method).
func newVol(phi, v, delta, vol float64) float64 {
	a := math.Log(vol * vol)
	f := func(x float64) float64 {
		ex := math.Exp(x)
		d := phi*phi + v + ex
		return ex*(delta*delta-phi*phi-v-ex)/(2*d*d) - (x-a)/(tau*tau)
	}
	lo := a
	var hi float64
	if delta*delta > phi*phi+v {
		hi = math.Log(delta*delta - phi*phi - v)
	} else {
		k := 1.0
		for f(a-k*tau) < 0 && k < 100 {
			k++
		}
		hi = a - k*tau
	}
	flo, fhi := f(lo), f(hi)
	for i := 0; i < 100 && math.Abs(hi-lo) > 1e-6; i++ {
		c := lo + (lo-hi)*flo/(fhi-flo)
		fc := f(c)
		if fc*fhi <= 0 {
			lo, flo = hi, fhi
		} else {
			flo /= 2
		}
		hi, fhi = c, fc
	}
	return math.Min(math.Exp(lo/2), maxVol)
}

func clampDeviation(d float64) float64 { return math.Min(math.Max(d, MinDeviation), MaxDeviation) }
