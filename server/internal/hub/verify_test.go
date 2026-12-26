package hub

import (
	"sync"
	"sync/atomic"
	"testing"
	"time"

	"ttt2-server/internal/config"
)

func TestTurns(t *testing.T) {
	var q turns
	now := time.Unix(1000, 0)
	// after a quiet time a burst goes at once
	for i := 0; i < 10; i++ {
		if at, ok := q.reserve(10, 10, time.Second, now); !ok || at.After(now) {
			t.Fatalf("turn %d of the burst: %v %v", i, at.Sub(now), ok)
		}
	}
	// the next ones wait their turn, one every 1/rate, in the order asked
	for i := 1; i <= 10; i++ {
		at, ok := q.reserve(10, 10, time.Second, now)
		if !ok || at.Sub(now) != time.Duration(i)*100*time.Millisecond {
			t.Fatalf("turn %d after the burst: %v %v", i, at.Sub(now), ok)
		}
	}
	// a turn further away than the longest wait is refused, and costs nothing
	if _, ok := q.reserve(10, 10, time.Second, now); ok {
		t.Fatal("a turn beyond the longest wait must be refused")
	}
	if at, ok := q.reserve(10, 10, time.Second, now.Add(100*time.Millisecond)); !ok || at.Sub(now) != 1100*time.Millisecond {
		t.Fatalf("a refused turn must not move the line: %v %v", at.Sub(now), ok)
	}
	// a quiet time fills the burst again, and no more than the burst
	now = now.Add(time.Hour)
	for i := 0; i < 10; i++ {
		if at, ok := q.reserve(10, 10, time.Second, now); !ok || at.After(now) {
			t.Fatalf("turn %d of the second burst: %v %v", i, at.Sub(now), ok)
		}
	}
	if at, ok := q.reserve(10, 10, time.Second, now); !ok || !at.After(now) {
		t.Fatal("the burst is at most `burst` turns")
	}
}

// More logins at once than the Steam checks' burst: the ones over it wait their turn, and none is refused. (Asked of
// the hub itself: one address may have only 4 logins in progress, so a test cannot bring that many over the network.)
func TestSteamCheckQueue(t *testing.T) {
	n := verifyPerSecond + verifyPerSecond/2
	s := start(t, config.Default(), fakeVerifier{id: 1})
	var wg sync.WaitGroup
	var refused, running, most atomic.Int64
	begin := time.Now()
	for i := 0; i < n; i++ {
		wg.Add(1)
		go func() {
			defer wg.Done()
			if !s.h.beginVerify() {
				refused.Add(1)
				return
			}
			now := running.Add(1)
			for m := most.Load(); now > m && !most.CompareAndSwap(m, now); m = most.Load() {
			}
			time.Sleep(20 * time.Millisecond) // a call to Steam takes a while
			running.Add(-1)
			<-s.h.verifies
		}()
	}
	wg.Wait()
	took := time.Since(begin)
	if refused.Load() != 0 {
		t.Fatalf("%d of %d logins refused", refused.Load(), n)
	}
	if most.Load() > verifyConcurrency {
		t.Fatalf("%d Steam checks at a time (limit %d)", most.Load(), verifyConcurrency)
	}
	// the half over the burst comes in at the rate: about half a second
	if took < 300*time.Millisecond || took > 3*time.Second {
		t.Fatalf("%d checks in %s: the rate did not hold", n, took)
	}
	t.Logf("%d checks in %s, at most %d at a time", n, took.Round(time.Millisecond), most.Load())
}

// Checks that take longer than the wait: the slots stay taken, and a login gives up after verifyMaxWait.
func TestSteamCheckSlotsTaken(t *testing.T) {
	if testing.Short() {
		t.Skip("waits verifyMaxWait")
	}
	s := start(t, config.Default(), fakeVerifier{id: 1})
	for i := 0; i < verifyConcurrency; i++ {
		if !s.h.beginVerify() {
			t.Fatalf("check %d refused", i)
		}
	}
	begin := time.Now()
	if s.h.beginVerify() {
		t.Fatal("a check beyond the slots must not start")
	}
	if took := time.Since(begin); took < verifyMaxWait-time.Second || took > verifyMaxWait+time.Second {
		t.Fatalf("gave up after %s, not %s", took, verifyMaxWait)
	}
	<-s.h.verifies
	if !s.h.beginVerify() {
		t.Fatal("a freed slot must be taken")
	}
}

// More logins at once than the line holds: the ones beyond the longest wait are told the server is busy.
func TestSteamCheckQueueFull(t *testing.T) {
	var q turns
	now := time.Now()
	in := 0
	for i := 0; i < 10000; i++ {
		if _, ok := q.reserve(verifyPerSecond, verifyPerSecond, verifyMaxWait, now); ok {
			in++
		}
	}
	want := verifyPerSecond + int(verifyMaxWait.Seconds()*verifyPerSecond)
	if in < want || in > want+1 {
		t.Fatalf("%d logins of 10000 at once got a turn, expected %d", in, want)
	}
}
