# TLWDOLG helicopter and NPC update

The helicopter path already visits the vertical waypoints in declaration order.
Its visible body (`helicopter01m`) previously started banking on a fixed timer,
two seconds after `heli1` started rising. The derived low/medium/high maps now
run `launch2_2.lua` at the final vertical waypoint instead. Banking therefore
starts at flight altitude, immediately before the horizontal segment. Original
content remains unchanged. Reapply with
`python tools/content-patches/fix_tlwdolg_heli_departure.py` after regenerating
derived maps; the patch is idempotent and preserves their byte encoding.

NPC combat, animation blending, health recovery and spacing settings are
documented in [PLAYER_HEALTH.md](PLAYER_HEALTH.md).

Automated checks cover original and derived helicopter ascent/departure order
and the derived banking callback, non-looping strikes and fatigue, combat state
restoration, NPC personal space, actual Bullet NPC-to-NPC collision, interrupted
animation blends with facial tracks, regeneration delay/reset and injured speed.
The existing lighting acceptance matrix is manual; CPU tests do not establish
visual GPU correctness or campaign gameplay acceptance.
