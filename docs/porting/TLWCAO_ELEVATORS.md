# TLWCAO elevator content repair

Both elevators now have independent Lua controllers. A landing button calls
the cabin to that floor, opens only that landing, and arms the entry trigger
for a journey to the other floor. A passenger arriving at the destination
does not immediately trigger a return journey. Both door leaves must report
closed before the train starts. Calls during movement are retained for the
other floor. Every door opening has a fixed ten-second window, timed from
the opening command using two ticks of the existing five-second timer.
Entering during that window schedules a passenger journey; it does not
close the doors early. Repeated button presses do not extend the window.
After ten seconds the doors close whether the passenger entered or not,
unless the cabin is occupied without a scheduled passenger journey.
In particular, arrival doors stay open until the passenger exits; the
ten-second closing window restarts on exit. A scheduled passenger ride
can still close its doors and depart while occupied. Stepping out before
departure cancels that passenger journey. With no journey or queued call,
the lift stays at its floor with the doors closed. A new button press
opens them again.

Each shaft has a separate full-height cabin-footprint occupancy trigger,
using `multiple`, `luaOnEnter`, and `luaOnLeave`, supported by the legacy
engine and the port. It retains occupancy throughout movement, jumping,
and crouching, independently of the narrow floor-specific ride triggers.
Reentering during an idle closure requests reopening (retried if the
legacy door is still completing its close). Queued calls from the other
floor wait for an arriving passenger to exit.

The original game's `reverseTrain` also starts the train, while the port's
command changes direction only. The controller explicitly calls `startTrain`
after changing direction to work with both versions. It also retries closing
doors through the existing five-second timer: original doors ignore a close
request while they are still opening.

The controller template is `tools/content-patches/tlwcao/elevators.lua`.
Run `python tools/fix_tlwcao_elevators.py` from the repository root to install
it and update game content (the game directories are ignored by Git).
The repair is already applied to the local game content:

- Original `run3/lua/chapters/tlwcao`: controller, startup and low startup,
  button wrappers, entry triggers, timer handlers, and event callback scripts.
- Original and TLWRM `run3/maps/{high,medium,low}/tlwcao/tlwcaos.xml`:
  endpoint arrival scripts, door-closed scripts and cabin occupancy triggers.
  Direct interaction with
  elevator2's left ground-floor door is disabled so it cannot bypass control.
- Both `lift0` button variants also call elevator1 (their doors already belonged
  to that shaft). The decorative `lift3` scripts no longer alter elevator1's
  old floor variable.

No engine code, executable, train path coordinates, or door speeds are changed.
Map XML edits are necessary to connect real train arrivals and door closure
events to Lua; journey completion does not depend on estimated travel time.
Restart the map to initialize the new controller.

Run `python tools/test_tlwcao_elevators.py` with the release build's `lua.dll`
available. It compiles the changed Lua scripts, checks callbacks in all six
map variants, and runs all four requested scenarios for each lift under both
original and port command semantics. It additionally checks door interlocks,
opening/closing overlap, repeated calls, simultaneous lifts, queued calls,
arrival-trigger suppression, ten-second idle/arrival closure, repeated-call
timeout preservation, occupied arrivals, deferred remote calls, cancelled
boarding, reentry during closure, and map reload reset. These are scripted checks;
physical passenger travel still needs an in-game playthrough.

## Movement sound

`run3/sounds/elevator_ussrt1.wav` was substantially quieter than the start
and stop effects: -23.73 dBFS RMS versus -12.45/-14.13 dBFS. The game WAV
is amplified by 3.6 (+11.13 dB), reaching -12.61 dBFS RMS and a peak of
0.875 with no clipped samples. Channels, sample rate, frame count, pitch,
and loop duration are preserved. No engine gain or other sound is changed.

`python tools/fix_tlwcao_lift_audio.py` applies/verifies this repair without
amplifying an already repaired file again. The original is retained at
`build/verification/tlwcao-audio/elevator_ussrt1.original.wav`.
