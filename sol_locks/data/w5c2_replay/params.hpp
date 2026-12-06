#pragma once
// W5-C2 locked trainer constants. Pilot builds (seeds 90001+) overrode these with -D; the confirmatory build uses
// exactly these defaults with no -D flags.
#ifndef NPROBE
#define NPROBE 48      // mutation-blind sparse probe tuples per contest (drawn before the mutation; shared by all arms)
#endif
#ifndef NDENSE
#define NDENSE 8       // dense full-pipeline samples per contest (scheduler depth mastery + ATP bounty; not selection)
#endif
#ifndef NCHECK
#define NCHECK 8       // dense depth-1 exact-byte observations of the visited parent per unlocked clause (scheduler only)
#endif
#ifndef SPARSE_DEN
#define SPARSE_DEN 8   // each argument bit of a probe is active with probability 1/SPARSE_DEN
#endif
#ifndef FOCUS_NUM
#define FOCUS_NUM 2    // while clauses remain locked: frontier focus w.p. FOCUS_NUM/4, else the lineage's weakest unlocked clause
#endif
#ifndef MASTER
#define MASTER 0.90    // frontier unlock: EMA of dense exact-byte on depth-1 frontier world
#endif
#ifndef DEPTHUP
#define DEPTHUP 0.80   // depth unlock: EMA of dense exact-byte on all-mastered challenge worlds at the current cap
#endif
#ifndef ACCEPT
#define ACCEPT 2       // 0: probe+dense total strictly better; 1: probe strictly better and dense not worse; 2: probe strictly better
#endif
