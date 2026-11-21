---- MODULE Pipeline ----------------------------------------------------------
(***************************************************************************)
(* End-to-end model of the BurrTools solve pipeline over ONE shared       *)
(* ThreadBudget (src/lib/thread_budget.h architecture note;               *)
(* design/2026-09-21-cpp20-concurrency.md sec. 1):                        *)
(*                                                                         *)
(*   Tier 1 (assembly): workers pop subtree tasks holding one token,      *)
(*   search, then submit found assemblies to Tier 2, yielding the token   *)
(*   across queue-space waits exactly like disassemblerpool.cpp submit(). *)
(*   Tier 2 (disassembly): workers hold one token per job and deliver     *)
(*   each result themselves, token-free, in whatever order jobs finish.   *)
(*                                                                         *)
(* This spec exists for the properties neither tier spec can state: the   *)
(* GLOBAL N-active-thread bound across both tiers, end-to-end no-loss     *)
(* from task to delivered solution, and stop propagation across the       *)
(* handoff. Tier-internal protocols (budget park re-check, gap-free       *)
(* numbering, salvage order) are covered by AssemblyPool.tla and          *)
(* DisasmPool.tla and                                                     *)
(* reused here in simplified form.                                        *)
(*                                                                         *)
(* NOT MODELED (deliberate gaps): task generation (atomic seed of K       *)
(* tasks; the stopped-generation class is SPEC-POOL-4), dynamic splits,  *)
(* abort() (covered in DisasmPool.tla), disassembly payloads, the result  *)
(* callback body, GUI. The result callback IS modeled as far as it       *)
(* waits: callbackMutex, which serialises deliveries, and submit()'s      *)
(* queue-space wait inside it. Both are waited for without a token (the   *)
(* assembler returns it before the lock and takes one again after), and   *)
(* SPEC-PIPE-6 checks that no wait anywhere holds one. Until 2026-12-10   *)
(* the model released the token at submit and so had no lock wait at     *)
(* all: the C++ waited for the lock holding its token, which starved the  *)
(* disassemblers, and no model could see it.                              *)
(*                                                                         *)
(* INVARIANT IDs:                                                         *)
(*   SPEC-PIPE-1 ..... global bound: tokens held by both tiers <= total   *)
(*   SPEC-PIPE-2 ..... end-to-end no-loss: task -> assembly -> delivery   *)
(*   SPEC-PIPE-3 ..... retired 2026-11-20 (ordered delivery: the merger   *)
(*                     is gone, result order is unspecified)              *)
(*   SPEC-PIPE-4 ..... the disassembly work queue stays bounded           *)
(*   SPEC-PIPE-5 ..... clean shutdown on every stop/drain interleaving    *)
(*   SPEC-PIPE-6 ..... every wait is token-free (thread_budget.h's        *)
(*                     deadlock rule): lock, queue space, budget, work    *)
(***************************************************************************)
EXTENDS Naturals, Integers, Sequences, FiniteSets, TLC

CONSTANTS
  NA,           (* assembly workers (C++: assembler task pool)            *)
  ND,           (* disassembly workers (C++: disassemblerPool_c workers)  *)
  BudgetTotal,  (* ONE shared ThreadBudget total (C++: pool size)         *)
  K,            (* assembly tasks seeded (each yields one assembly)       *)
  MaxQ          (* disassembly work queue bound (C++: max_queue_size)     *)

ASSUME NA \in Nat /\ NA > 0
ASSUME ND \in Nat /\ ND > 0
ASSUME BudgetTotal \in Nat /\ BudgetTotal > 0
ASSUME K \in Nat /\ K > 0
ASSUME MaxQ \in Nat /\ MaxQ > 0

AWorkers == 1..NA
DWorkers == (NA + 1)..(NA + ND)
NoJob == -1

(* --algorithm Pipeline {

  variables
    \* Tier 1 state (AssemblyTaskPool, simplified: fixed seed, no splits)
    aq = [i \in 1..K |-> i],             (* assembly task queue             *)
    activeA = 0,
    completedA = 0,                      (* == nextSubmit: one assembly each *)
    adone = [w \in AWorkers |-> FALSE],
    holdsA = [w \in AWorkers |-> FALSE],
    hasTaskA = [w \in AWorkers |-> FALSE],
    \* Shared budget
    available = BudgetTotal,
    \* Tier 2 state (disassemblerPool_c, simplified: no abort)
    dq = <<>>,                           (* disassembly work queue (seqNos) *)
    nextSubmit = 0,
    delivered = <<>>,
    salvagedSeq = <<>>,
    salvagedInFlight = {},               (* jobs given up at a stop         *)
    busy = [w \in DWorkers |-> NoJob],
    finished = FALSE,
    stopReq = FALSE,
    ddone = [w \in DWorkers |-> FALSE],
    holdsD = [w \in DWorkers |-> FALSE],
    \* callbackMutex owner (0: free)
    cbOwner = 0;

  \* Tier 1 worker: pop holding a token, search, deliver token-free under
  \* callbackMutex (submit() waits for queue space there), take a token
  \* again, finish.
  \* Budget-park machinery mirrors AssemblyPool.tla (PoolWait/Park/
  \* RecheckRel/Pop/Fin/ShedTok); the task body additionally submits.
  fair process (aworker \in 1..NA)
  variables atask = 0, delivering = FALSE;
  {
  ALoop:
    while (~adone[self]) {
    AWait:
      await Len(aq) > 0 \/ activeA = 0 \/ stopReq;
      if (stopReq) {
        adone[self] := TRUE;
      } else if (Len(aq) = 0) {
        assert activeA = 0;
        adone[self] := TRUE;
      } else {
        if (~holdsA[self]) {
          if (available > 0) {
            available := available - 1;
            holdsA[self] := TRUE;
          } else {
          APark:
            await available > 0 \/ stopReq;
            if (stopReq) {
              adone[self] := TRUE;
            } else {
              available := available - 1;
              holdsA[self] := TRUE;
              if (Len(aq) = 0 \/ stopReq) {
            ARecheckRel:
                available := available + 1;
                holdsA[self] := FALSE;
                if (stopReq) {
                  adone[self] := TRUE;
                } else if (Len(aq) = 0 /\ activeA = 0) {
                  adone[self] := TRUE;
                };
              };
            };
          };
        };
      APop:
        if (~adone[self] /\ holdsA[self] /\ Len(aq) > 0) {
          atask := Head(aq);
          aq := Tail(aq);
          activeA := activeA + 1;
          hasTaskA[self] := TRUE;
        };
      ASubmit:
        \* Abstract search is instantaneous. The found assembly goes to the
        \* result callback, serialised by callbackMutex (assembler_1.cpp),
        \* and is delivered TOKEN-FREE: the token is returned before the
        \* lock wait and taken again after the delivery. The thread inside
        \* the callback can wait in submit() for queue space, which only
        \* disassemblers make, and they need tokens; siblings parked on the
        \* lock with their tokens starved them (one disassembler running
        \* on 8 cores, 2026-12-10) and with fewer tokens than assemblers
        \* deadlock (TokenFreeWaits, PipelineCallback.cfg).
        \* Terminal delivery requeues the task (C++ retry/salvage path: back
        \* to the queue, unit discharged). Counter pairing per step, so the
        \* inventory below is exact in every state: pop moves queue->active;
        \* requeue moves active->queue; submit moves active->completed
        \* (+disasm side).
        if (hasTaskA[self] /\ holdsA[self]) {
          available := available + 1;
          holdsA[self] := FALSE;
        };
      ACb:
        \* lock_guard(callbackMutex): a plain mutex wait, no terminal exit
        if (hasTaskA[self]) {
          await cbOwner = 0;
          cbOwner := self;
          delivering := TRUE;
        };
      ASpace:
        \* submit() of a thread without a token (hadToken false): waits for
        \* space under queue_mutex and enqueues in the same critical
        \* section, so no slot can be lost in between.
        if (hasTaskA[self]) {
          await Len(dq) < MaxQ \/ stopReq;
          if (stopReq) {
            aq := Append(aq, atask);
            activeA := activeA - 1;
            atask := 0;
            hasTaskA[self] := FALSE;
          } else {
            dq := Append(dq, nextSubmit);
            nextSubmit := nextSubmit + 1;
            completedA := completedA + 1;
            activeA := activeA - 1;
            atask := 0;
            hasTaskA[self] := FALSE;
          };
          cbOwner := 0;
        };
      AResume:
        \* the token again before searching on (ThreadBudget::acquire with
        \* the run's stop as terminal); the task body ends here, so AFin
        \* returns it at once
        if (delivering) {
          delivering := FALSE;
          await available > 0 \/ stopReq;
          if (~stopReq) {
            available := available - 1;
            holdsA[self] := TRUE;
          };
        };
      AFin:
        \* finishTask: return the token (no-op unless held). Also sheds a
        \* reservation stranded by a label split between reserve and pop
        \* (see AssemblyPool.tla ShedTok): reaching here holding a token
        \* without a task is model-only, and must not survive the step.
        if (holdsA[self]) {
          available := available + 1;
          holdsA[self] := FALSE;
        };
      };
    };
  }

  \* Tier 2 worker: pop, hold one token across the job, file in order.
  fair process (dworker \in (NA + 1)..(NA + ND))
  variables seq = NoJob;
  {
  DLoop:
    while (~ddone[self]) {
    DWait:
      \* No stopReq in this predicate (faithful to worker_loop).
      await Len(dq) > 0 \/ finished;
      if (Len(dq) = 0) {
        if (finished) {
          ddone[self] := TRUE;
        };
      } else {
        seq := Head(dq);
        dq := Tail(dq);
        busy[self] := seq;
        \* Budget gate: one shared token across the job. The park has no
        \* terminal exit (faithful: finish()/requestStop() both require
        \* draining to proceed); every holder always completes because all
        \* work steps are atomic, so TLC proves the park always resolves.
        if (~holdsD[self]) {
          if (available > 0) {
            available := available - 1;
            holdsD[self] := TRUE;
          } else {
        DPark:
            await available > 0;
            available := available - 1;
            holdsD[self] := TRUE;
          };
        };
        \* C++ releases the budget token before delivering (worker_loop():
        \* release, then on_result, which may block on a host's
        \* bounded queue), so no wait in this model may hold a token --
        \* the token-free-wait rule the spec enforces by construction.
        \* Abstract disassembly (token held), then release.
      DRel:
        available := available + 1;
        holdsD[self] := FALSE;
        if (stopReq) {
          \* The stop reached the job (worker_loop): given up, token
          \* already returned, and salvaged (the salvage order is
          \* DisasmPool.tla's).
          salvagedInFlight := salvagedInFlight \cup {seq};
          busy[self] := NoJob;
          seq := NoJob;
        } else {
          \* Deliver directly, token already returned, in completion order.
        DDeliver:
          delivered := Append(delivered, seq);
          busy[self] := NoJob;
          seq := NoJob;
        };
      };
    };
  }

  \* requestStop(): salvage the disassembly queue in one step (C++ holds
  \* queue_mutex across the drain); assembly tasks stay queued (C++
  \* drain() preserves them for resume).
  process (stopper = -1)
  {
  StopDo:
    either {
      stopReq := TRUE;
    DSalv:
      salvagedSeq := salvagedSeq \o dq;
      dq := <<>>;
    } or {
      skip;
    };
  }

  \* finish() once Tier 1 is fully submitted, or after a stop once its
  \* workers are gone (C++ joins the assembler before draining Tier 2).
  fair process (finisher = -2)
  {
  FinWait:
    await completedA = K \/ (stopReq /\ (\A w \in AWorkers : adone[w]));
    finished := TRUE;
  }

} *)
\* BEGIN TRANSLATION
VARIABLES aq, activeA, completedA, adone, holdsA, hasTaskA, available, dq, 
          nextSubmit, delivered, salvagedSeq, salvagedInFlight, busy, 
          finished, stopReq, ddone, holdsD, cbOwner, pc, atask, delivering, 
          seq

vars == << aq, activeA, completedA, adone, holdsA, hasTaskA, available, dq, 
           nextSubmit, delivered, salvagedSeq, salvagedInFlight, busy, 
           finished, stopReq, ddone, holdsD, cbOwner, pc, atask, delivering, 
           seq >>

ProcSet == (1..NA) \cup ((NA + 1)..(NA + ND)) \cup {-1} \cup {-2}

Init == (* Global variables *)
        /\ aq = [i \in 1..K |-> i]
        /\ activeA = 0
        /\ completedA = 0
        /\ adone = [w \in AWorkers |-> FALSE]
        /\ holdsA = [w \in AWorkers |-> FALSE]
        /\ hasTaskA = [w \in AWorkers |-> FALSE]
        /\ available = BudgetTotal
        /\ dq = <<>>
        /\ nextSubmit = 0
        /\ delivered = <<>>
        /\ salvagedSeq = <<>>
        /\ salvagedInFlight = {}
        /\ busy = [w \in DWorkers |-> NoJob]
        /\ finished = FALSE
        /\ stopReq = FALSE
        /\ ddone = [w \in DWorkers |-> FALSE]
        /\ holdsD = [w \in DWorkers |-> FALSE]
        /\ cbOwner = 0
        (* Process aworker *)
        /\ atask = [self \in 1..NA |-> 0]
        /\ delivering = [self \in 1..NA |-> FALSE]
        (* Process dworker *)
        /\ seq = [self \in (NA + 1)..(NA + ND) |-> NoJob]
        /\ pc = [self \in ProcSet |-> CASE self \in 1..NA -> "ALoop"
                                        [] self \in (NA + 1)..(NA + ND) -> "DLoop"
                                        [] self = -1 -> "StopDo"
                                        [] self = -2 -> "FinWait"]

ALoop(self) == /\ pc[self] = "ALoop"
               /\ IF ~adone[self]
                     THEN /\ pc' = [pc EXCEPT ![self] = "AWait"]
                     ELSE /\ pc' = [pc EXCEPT ![self] = "Done"]
               /\ UNCHANGED << aq, activeA, completedA, adone, holdsA, 
                               hasTaskA, available, dq, nextSubmit, delivered, 
                               salvagedSeq, salvagedInFlight, busy, finished, 
                               stopReq, ddone, holdsD, cbOwner, atask, 
                               delivering, seq >>

AWait(self) == /\ pc[self] = "AWait"
               /\ Len(aq) > 0 \/ activeA = 0 \/ stopReq
               /\ IF stopReq
                     THEN /\ adone' = [adone EXCEPT ![self] = TRUE]
                          /\ pc' = [pc EXCEPT ![self] = "ALoop"]
                          /\ UNCHANGED << holdsA, available >>
                     ELSE /\ IF Len(aq) = 0
                                THEN /\ Assert(activeA = 0, 
                                               "Failure of assertion at line 103, column 9.")
                                     /\ adone' = [adone EXCEPT ![self] = TRUE]
                                     /\ pc' = [pc EXCEPT ![self] = "ALoop"]
                                     /\ UNCHANGED << holdsA, available >>
                                ELSE /\ IF ~holdsA[self]
                                           THEN /\ IF available > 0
                                                      THEN /\ available' = available - 1
                                                           /\ holdsA' = [holdsA EXCEPT ![self] = TRUE]
                                                           /\ pc' = [pc EXCEPT ![self] = "APop"]
                                                      ELSE /\ pc' = [pc EXCEPT ![self] = "APark"]
                                                           /\ UNCHANGED << holdsA, 
                                                                           available >>
                                           ELSE /\ pc' = [pc EXCEPT ![self] = "APop"]
                                                /\ UNCHANGED << holdsA, 
                                                                available >>
                                     /\ adone' = adone
               /\ UNCHANGED << aq, activeA, completedA, hasTaskA, dq, 
                               nextSubmit, delivered, salvagedSeq, 
                               salvagedInFlight, busy, finished, stopReq, 
                               ddone, holdsD, cbOwner, atask, delivering, seq >>

APop(self) == /\ pc[self] = "APop"
              /\ IF ~adone[self] /\ holdsA[self] /\ Len(aq) > 0
                    THEN /\ atask' = [atask EXCEPT ![self] = Head(aq)]
                         /\ aq' = Tail(aq)
                         /\ activeA' = activeA + 1
                         /\ hasTaskA' = [hasTaskA EXCEPT ![self] = TRUE]
                    ELSE /\ TRUE
                         /\ UNCHANGED << aq, activeA, hasTaskA, atask >>
              /\ pc' = [pc EXCEPT ![self] = "ASubmit"]
              /\ UNCHANGED << completedA, adone, holdsA, available, dq, 
                              nextSubmit, delivered, salvagedSeq, 
                              salvagedInFlight, busy, finished, stopReq, ddone, 
                              holdsD, cbOwner, delivering, seq >>

ASubmit(self) == /\ pc[self] = "ASubmit"
                 /\ IF hasTaskA[self] /\ holdsA[self]
                       THEN /\ available' = available + 1
                            /\ holdsA' = [holdsA EXCEPT ![self] = FALSE]
                       ELSE /\ TRUE
                            /\ UNCHANGED << holdsA, available >>
                 /\ pc' = [pc EXCEPT ![self] = "ACb"]
                 /\ UNCHANGED << aq, activeA, completedA, adone, hasTaskA, dq, 
                                 nextSubmit, delivered, salvagedSeq, 
                                 salvagedInFlight, busy, finished, stopReq, 
                                 ddone, holdsD, cbOwner, atask, delivering, 
                                 seq >>

ACb(self) == /\ pc[self] = "ACb"
             /\ IF hasTaskA[self]
                   THEN /\ cbOwner = 0
                        /\ cbOwner' = self
                        /\ delivering' = [delivering EXCEPT ![self] = TRUE]
                   ELSE /\ TRUE
                        /\ UNCHANGED << cbOwner, delivering >>
             /\ pc' = [pc EXCEPT ![self] = "ASpace"]
             /\ UNCHANGED << aq, activeA, completedA, adone, holdsA, hasTaskA, 
                             available, dq, nextSubmit, delivered, salvagedSeq, 
                             salvagedInFlight, busy, finished, stopReq, ddone, 
                             holdsD, atask, seq >>

ASpace(self) == /\ pc[self] = "ASpace"
                /\ IF hasTaskA[self]
                      THEN /\ Len(dq) < MaxQ \/ stopReq
                           /\ IF stopReq
                                 THEN /\ aq' = Append(aq, atask[self])
                                      /\ activeA' = activeA - 1
                                      /\ atask' = [atask EXCEPT ![self] = 0]
                                      /\ hasTaskA' = [hasTaskA EXCEPT ![self] = FALSE]
                                      /\ UNCHANGED << completedA, dq, 
                                                      nextSubmit >>
                                 ELSE /\ dq' = Append(dq, nextSubmit)
                                      /\ nextSubmit' = nextSubmit + 1
                                      /\ completedA' = completedA + 1
                                      /\ activeA' = activeA - 1
                                      /\ atask' = [atask EXCEPT ![self] = 0]
                                      /\ hasTaskA' = [hasTaskA EXCEPT ![self] = FALSE]
                                      /\ aq' = aq
                           /\ cbOwner' = 0
                      ELSE /\ TRUE
                           /\ UNCHANGED << aq, activeA, completedA, hasTaskA, 
                                           dq, nextSubmit, cbOwner, atask >>
                /\ pc' = [pc EXCEPT ![self] = "AResume"]
                /\ UNCHANGED << adone, holdsA, available, delivered, 
                                salvagedSeq, salvagedInFlight, busy, finished, 
                                stopReq, ddone, holdsD, delivering, seq >>

AResume(self) == /\ pc[self] = "AResume"
                 /\ IF delivering[self]
                       THEN /\ delivering' = [delivering EXCEPT ![self] = FALSE]
                            /\ available > 0 \/ stopReq
                            /\ IF ~stopReq
                                  THEN /\ available' = available - 1
                                       /\ holdsA' = [holdsA EXCEPT ![self] = TRUE]
                                  ELSE /\ TRUE
                                       /\ UNCHANGED << holdsA, available >>
                       ELSE /\ TRUE
                            /\ UNCHANGED << holdsA, available, delivering >>
                 /\ pc' = [pc EXCEPT ![self] = "AFin"]
                 /\ UNCHANGED << aq, activeA, completedA, adone, hasTaskA, dq, 
                                 nextSubmit, delivered, salvagedSeq, 
                                 salvagedInFlight, busy, finished, stopReq, 
                                 ddone, holdsD, cbOwner, atask, seq >>

AFin(self) == /\ pc[self] = "AFin"
              /\ IF holdsA[self]
                    THEN /\ available' = available + 1
                         /\ holdsA' = [holdsA EXCEPT ![self] = FALSE]
                    ELSE /\ TRUE
                         /\ UNCHANGED << holdsA, available >>
              /\ pc' = [pc EXCEPT ![self] = "ALoop"]
              /\ UNCHANGED << aq, activeA, completedA, adone, hasTaskA, dq, 
                              nextSubmit, delivered, salvagedSeq, 
                              salvagedInFlight, busy, finished, stopReq, ddone, 
                              holdsD, cbOwner, atask, delivering, seq >>

APark(self) == /\ pc[self] = "APark"
               /\ available > 0 \/ stopReq
               /\ IF stopReq
                     THEN /\ adone' = [adone EXCEPT ![self] = TRUE]
                          /\ pc' = [pc EXCEPT ![self] = "APop"]
                          /\ UNCHANGED << holdsA, available >>
                     ELSE /\ available' = available - 1
                          /\ holdsA' = [holdsA EXCEPT ![self] = TRUE]
                          /\ IF Len(aq) = 0 \/ stopReq
                                THEN /\ pc' = [pc EXCEPT ![self] = "ARecheckRel"]
                                ELSE /\ pc' = [pc EXCEPT ![self] = "APop"]
                          /\ adone' = adone
               /\ UNCHANGED << aq, activeA, completedA, hasTaskA, dq, 
                               nextSubmit, delivered, salvagedSeq, 
                               salvagedInFlight, busy, finished, stopReq, 
                               ddone, holdsD, cbOwner, atask, delivering, seq >>

ARecheckRel(self) == /\ pc[self] = "ARecheckRel"
                     /\ available' = available + 1
                     /\ holdsA' = [holdsA EXCEPT ![self] = FALSE]
                     /\ IF stopReq
                           THEN /\ adone' = [adone EXCEPT ![self] = TRUE]
                           ELSE /\ IF Len(aq) = 0 /\ activeA = 0
                                      THEN /\ adone' = [adone EXCEPT ![self] = TRUE]
                                      ELSE /\ TRUE
                                           /\ adone' = adone
                     /\ pc' = [pc EXCEPT ![self] = "APop"]
                     /\ UNCHANGED << aq, activeA, completedA, hasTaskA, dq, 
                                     nextSubmit, delivered, salvagedSeq, 
                                     salvagedInFlight, busy, finished, stopReq, 
                                     ddone, holdsD, cbOwner, atask, delivering, 
                                     seq >>

aworker(self) == ALoop(self) \/ AWait(self) \/ APop(self) \/ ASubmit(self)
                    \/ ACb(self) \/ ASpace(self) \/ AResume(self)
                    \/ AFin(self) \/ APark(self) \/ ARecheckRel(self)

DLoop(self) == /\ pc[self] = "DLoop"
               /\ IF ~ddone[self]
                     THEN /\ pc' = [pc EXCEPT ![self] = "DWait"]
                     ELSE /\ pc' = [pc EXCEPT ![self] = "Done"]
               /\ UNCHANGED << aq, activeA, completedA, adone, holdsA, 
                               hasTaskA, available, dq, nextSubmit, delivered, 
                               salvagedSeq, salvagedInFlight, busy, finished, 
                               stopReq, ddone, holdsD, cbOwner, atask, 
                               delivering, seq >>

DWait(self) == /\ pc[self] = "DWait"
               /\ Len(dq) > 0 \/ finished
               /\ IF Len(dq) = 0
                     THEN /\ IF finished
                                THEN /\ ddone' = [ddone EXCEPT ![self] = TRUE]
                                ELSE /\ TRUE
                                     /\ ddone' = ddone
                          /\ pc' = [pc EXCEPT ![self] = "DLoop"]
                          /\ UNCHANGED << available, dq, busy, holdsD, seq >>
                     ELSE /\ seq' = [seq EXCEPT ![self] = Head(dq)]
                          /\ dq' = Tail(dq)
                          /\ busy' = [busy EXCEPT ![self] = seq'[self]]
                          /\ IF ~holdsD[self]
                                THEN /\ IF available > 0
                                           THEN /\ available' = available - 1
                                                /\ holdsD' = [holdsD EXCEPT ![self] = TRUE]
                                                /\ pc' = [pc EXCEPT ![self] = "DRel"]
                                           ELSE /\ pc' = [pc EXCEPT ![self] = "DPark"]
                                                /\ UNCHANGED << available, 
                                                                holdsD >>
                                ELSE /\ pc' = [pc EXCEPT ![self] = "DRel"]
                                     /\ UNCHANGED << available, holdsD >>
                          /\ ddone' = ddone
               /\ UNCHANGED << aq, activeA, completedA, adone, holdsA, 
                               hasTaskA, nextSubmit, delivered, salvagedSeq, 
                               salvagedInFlight, finished, stopReq, cbOwner, 
                               atask, delivering >>

DRel(self) == /\ pc[self] = "DRel"
              /\ available' = available + 1
              /\ holdsD' = [holdsD EXCEPT ![self] = FALSE]
              /\ IF stopReq
                    THEN /\ salvagedInFlight' = (salvagedInFlight \cup {seq[self]})
                         /\ busy' = [busy EXCEPT ![self] = NoJob]
                         /\ seq' = [seq EXCEPT ![self] = NoJob]
                         /\ pc' = [pc EXCEPT ![self] = "DLoop"]
                    ELSE /\ pc' = [pc EXCEPT ![self] = "DDeliver"]
                         /\ UNCHANGED << salvagedInFlight, busy, seq >>
              /\ UNCHANGED << aq, activeA, completedA, adone, holdsA, hasTaskA, 
                              dq, nextSubmit, delivered, salvagedSeq, finished, 
                              stopReq, ddone, cbOwner, atask, delivering >>

DDeliver(self) == /\ pc[self] = "DDeliver"
                  /\ delivered' = Append(delivered, seq[self])
                  /\ busy' = [busy EXCEPT ![self] = NoJob]
                  /\ seq' = [seq EXCEPT ![self] = NoJob]
                  /\ pc' = [pc EXCEPT ![self] = "DLoop"]
                  /\ UNCHANGED << aq, activeA, completedA, adone, holdsA, 
                                  hasTaskA, available, dq, nextSubmit, 
                                  salvagedSeq, salvagedInFlight, finished, 
                                  stopReq, ddone, holdsD, cbOwner, atask, 
                                  delivering >>

DPark(self) == /\ pc[self] = "DPark"
               /\ available > 0
               /\ available' = available - 1
               /\ holdsD' = [holdsD EXCEPT ![self] = TRUE]
               /\ pc' = [pc EXCEPT ![self] = "DRel"]
               /\ UNCHANGED << aq, activeA, completedA, adone, holdsA, 
                               hasTaskA, dq, nextSubmit, delivered, 
                               salvagedSeq, salvagedInFlight, busy, finished, 
                               stopReq, ddone, cbOwner, atask, delivering, seq >>

dworker(self) == DLoop(self) \/ DWait(self) \/ DRel(self) \/ DDeliver(self)
                    \/ DPark(self)

StopDo == /\ pc[-1] = "StopDo"
          /\ \/ /\ stopReq' = TRUE
                /\ pc' = [pc EXCEPT ![-1] = "DSalv"]
             \/ /\ TRUE
                /\ pc' = [pc EXCEPT ![-1] = "Done"]
                /\ UNCHANGED stopReq
          /\ UNCHANGED << aq, activeA, completedA, adone, holdsA, hasTaskA, 
                          available, dq, nextSubmit, delivered, salvagedSeq, 
                          salvagedInFlight, busy, finished, ddone, holdsD, 
                          cbOwner, atask, delivering, seq >>

DSalv == /\ pc[-1] = "DSalv"
         /\ salvagedSeq' = salvagedSeq \o dq
         /\ dq' = <<>>
         /\ pc' = [pc EXCEPT ![-1] = "Done"]
         /\ UNCHANGED << aq, activeA, completedA, adone, holdsA, hasTaskA, 
                         available, nextSubmit, delivered, salvagedInFlight, 
                         busy, finished, stopReq, ddone, holdsD, cbOwner, 
                         atask, delivering, seq >>

stopper == StopDo \/ DSalv

FinWait == /\ pc[-2] = "FinWait"
           /\ completedA = K \/ (stopReq /\ (\A w \in AWorkers : adone[w]))
           /\ finished' = TRUE
           /\ pc' = [pc EXCEPT ![-2] = "Done"]
           /\ UNCHANGED << aq, activeA, completedA, adone, holdsA, hasTaskA, 
                           available, dq, nextSubmit, delivered, salvagedSeq, 
                           salvagedInFlight, busy, stopReq, ddone, holdsD, 
                           cbOwner, atask, delivering, seq >>

finisher == FinWait

(* Allow infinite stuttering to prevent deadlock on termination. *)
Terminating == /\ \A self \in ProcSet: pc[self] = "Done"
               /\ UNCHANGED vars

Next == stopper \/ finisher
           \/ (\E self \in 1..NA: aworker(self))
           \/ (\E self \in (NA + 1)..(NA + ND): dworker(self))
           \/ Terminating

Spec == /\ Init /\ [][Next]_vars
        /\ \A self \in 1..NA : WF_vars(aworker(self))
        /\ \A self \in (NA + 1)..(NA + ND) : WF_vars(dworker(self))
        /\ WF_vars(finisher)

Termination == <>(\A self \in ProcSet: pc[self] = "Done")

\* END TRANSLATION

(***************************************************************************)
(* Checkable properties.                                                   *)
(***************************************************************************)
HeldA == {w \in AWorkers : holdsA[w]}
HeldD == {w \in DWorkers : holdsD[w]}
TaskHoldersA == {w \in AWorkers : hasTaskA[w]}
InflightD == Cardinality({w \in DWorkers : busy[w] /= NoJob})

TypeOK ==
  /\ aq \in Seq(Nat)
  /\ activeA \in Nat /\ completedA \in Nat
  /\ available \in 0..BudgetTotal
  /\ dq \in Seq(Nat)
  /\ nextSubmit \in Nat
  /\ \A i \in 1..Len(delivered) : delivered[i] \in Nat
  /\ \A i \in 1..Len(salvagedSeq) : salvagedSeq[i] \in Nat
  /\ salvagedInFlight \subseteq Nat
  /\ \A w \in DWorkers : busy[w] = NoJob \/ busy[w] \in Nat
  /\ finished \in BOOLEAN /\ stopReq \in BOOLEAN

(* SPEC-PIPE-1: one shared budget across both tiers. Takes/returns pair
   up globally, so working threads (one token each) never exceed total.
   Note what is NOT bounded: open assembly tasks plus in-flight
   disassembly CAN exceed total -- an assembler yielded in its submit
   wait (token released, task still open) while a disassembler works is
   the designed pipeline overlap. The bound is on holders, i.e. threads
   actually executing work. *)
BudgetConservation ==
  available + Cardinality(HeldA) + Cardinality(HeldD) = BudgetTotal

(* SPEC-PIPE-1, per-worker form: every thread that is actually working
 * holds a token. Together with conservation this gives "working threads
 * <= total". Conservation alone cannot see a missing acquire (the counter
 * still balances), so this is the half that carries the bound.
 * A tier: at ASubmit a popped task is still owned and the token -- required
 * by APop and released only inside this step -- is still held.
 * D tier: at DRel the job is owned and the token -- acquired in DWait or
 * DPark -- is released only inside this step (release precedes the DFile
 * delivery, mirroring worker_loop()). *)
WorkersHoldTokens ==
  /\ \A w \in AWorkers : (pc[w] = "ASubmit" /\ hasTaskA[w]) => holdsA[w]
  /\ \A w \in DWorkers : pc[w] = "DRel" => holdsD[w]

(* Tier 1 pairing + inventory (cf. SPEC-POOL-1/2, simplified: no splits).
   Every step conserves by construction (see ASubmit comment). *)
PairingA == activeA = Cardinality(TaskHoldersA)
AssemblyConservation == completedA + activeA + Len(aq) = K

(* Each completion submits exactly one assembly, in the same step. *)
SubmittedEqualsCompleted == nextSubmit = completedA

(* Tier 2 inventory (cf. SPEC-DIS-5, simplified: no abort/refuse paths). *)
DisasmConservation ==
  nextSubmit = Len(delivered) + Len(dq) + InflightD + Len(salvagedSeq)
             + Cardinality(salvagedInFlight)

(* SPEC-PIPE-2, no duplicates: each seqNo is delivered at most once. The
   delivery order is unspecified (SPEC-PIPE-3 retired). *)
NoDuplicateDelivery ==
  \A i \in 1..Len(delivered) :
    \A j \in 1..Len(delivered) :
      i /= j => delivered[i] /= delivered[j]

(* SPEC-PIPE-6: thread_budget.h's load-bearing deadlock rule, checked
   rather than assumed: no thread waits holding a token -- not for the
   callback lock, queue space, a token or work. A waiter holding one takes
   it from the threads its wait depends on (with fewer tokens than
   assemblers: deadlock; with as many: one disassembler left running). *)
(* A label counts where its step waits: ACb and ASpace only for a worker
   delivering a task, AResume only after a delivery (a worker that popped
   nothing passes them, still holding its reservation, to AFin). *)
WaitingA(w) ==
  \/ pc[w] \in {"AWait", "APark"}
  \/ pc[w] \in {"ACb", "ASpace"} /\ hasTaskA[w]
  \/ pc[w] = "AResume" /\ delivering[w]
TokenFreeWaits ==
  /\ \A w \in AWorkers : WaitingA(w) => ~holdsA[w]
  /\ \A w \in DWorkers : pc[w] \in {"DWait", "DPark"} => ~holdsD[w]

(* the callback lock is held only by a worker delivering in ASpace *)
CallbackLockHeld == cbOwner /= 0 => pc[cbOwner] = "ASpace"

(* SPEC-PIPE-4: the disassembly work queue stays bounded. *)
QueueBounded == Len(dq) <= MaxQ

(* SPEC-PIPE-5: clean shutdown. *)
CleanShutdown ==
  /\ \A w \in AWorkers : adone[w] => (~hasTaskA[w] /\ ~holdsA[w])
  /\ \A w \in DWorkers : ddone[w] => busy[w] = NoJob

(* Liveness: every run ends -- full submission and drain, or stop with
   the queue salvaged and in-flight jobs given up or completed. *)
AllTerminate ==
  <>((\A w \in AWorkers : adone[w]) /\ (\A w \in DWorkers : ddone[w]))
=============================================================================
