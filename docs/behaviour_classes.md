# Player behaviour classes (sub_820F6F48(table, layer, class, player))

Names read from each class object's vtable slot 5 (returns its name), 5 Dec 2026. Layers:

| layer | classes | family |
|---|---|---|
| 0 | 0-3 | Team: NULL, SoloPractice, 3on3, Practice |
| 1 | 4-30 | Strategy: NULL, Idle, SoloPractice, 3on3 offense/defense variants, Battle, Inbound, Practice |
| 2 | 31-65 | Assign: 31 NULL, 32 User, 33 Attack, 34 Defend, 46 Inbound, 47 ReceiveInbound, 48 DefendInbound, 49 Celebrate, 62 WatchDemo ... |
| 3 | 66-87 | Action: 66 NULL, 67 Pass, 69 Shoot, 73 Attack, 74 Defend, 75 Celebrate, 83 Taunt, 84 Punk ... |
| 4 | 88-111 | Move: 88 NULL, 89 Stand, 90 Stop, 95 ToDefend, 101 ToInbound, 104 ToCourt ... |
| 5 | 112-115 | Navigation: 112 NULL, 113 SimpleNavigation, 114 Intercept, 115 Stop |
| 6 | 116-117 | Choreography: 116 NULL, 117 PerformanceANT |
| 7 | 118-125 | Gameplay: 118 NULL, 119 Offense, 120 Defense, 121 BallCarrier, 122 Baller, 123 Inbound, 124 Practice, 125 PracticeBallCarrier |

Finding: when a story match world loads, the game first gives every player the NULL class on layers 2-7 (31/66/88/112/116/118),
then SimpleNavigation (113) and PerformanceANT (117), and about 0.1 s later the match classes (Inbound 123, Offense/Defense...).
The free roam's "idle" set is therefore the game's own all-NULL set - no practice behaviour - but with all behaviours NULL the
animation system still shows the basketball ready stance. Story idle poses (SigSIM_CreateBaller_Idle, SigSIM_Relaxed,
SigSIM_Crowd_Sitting / LeanBack / LeanLeft) have to be asked of the animation system directly (PerformanceANT / signals).
The ballers hanging around the story court (no team) get no behaviour calls at all: they are driven by the court's own system.
