# Player health and hostile attacks

Players spawn with 100 health. Damage from NPCs, scripted damage events, and
landings uses the same clamped health pool. Living players regenerate two
health per second after five seconds without damage. Damage restarts this delay.
Low health reduces walking/running speed and smoothly desaturates and reddens
the image through a separate color-correction pass. Chapter color settings
remain intact. Colors recover as health regenerates. At zero health, movement,
inventory use, and attacks are disabled. **R** reloads the current map. The death
overlay is disabled by default. Reloading starts a fresh map
instance with full health; it is not a checkpoint restore.

Death starts the camera-relative `fall` cutscene from `run3/core/fall.xml`,
next to `shock.xml` (with `run3/game/fall.xml` as a fallback location).
The default fall is half-strength shock: a 40 cm drop and half the tilt,
without the get-up motion or shock timers. Its `holdFinal="true"` setting
keeps the fallen camera and hidden HUD until revival or map reload.
`health 100` releases the fall camera; a later death starts it afresh.
The death overlay setting does not affect the fall scene. Other games can
customize its frames or omit the file to retain the previous death camera.

With Developer mode enabled, the console supports:

| Command | Effect |
| --- | --- |
| `health` | Display current and maximum health, including god-mode status. |
| `health 75` | Set health to an absolute value between 0 and 100; positive health revives the player in place. |
| `god` | Toggle immunity to all incoming damage. |
| `god on` / `god off` | Explicitly enable or disable immunity. |
| `respawn` | Reload the current map with full health. |

God mode remains selected across map changes. It does not revive an already
dead player; use `health 100`, `respawn`, or R. Health changes are printed to the
console/log, and the player debug page also displays health. Console health
assignment is an administrative edit and intentionally bypasses god mode.

## Falls

Landing damage uses the peak downward velocity during the current airborne
fall, captured before Bullet resolves the landing. The default safe landing
speed is 750 cm/s and the lethal speed is 1400 cm/s. Between them, damage grows
with squared speed (impact energy), from zero to 100. Under standard gravity,
damage begins around a 2.9-metre drop and a roughly 10-metre drop is lethal.
Actual landing speeds determine damage, rather than an assumed fall height.

Normal jumps, steps, and short drops are safe. A landing damages only once;
resting contacts do not repeatedly damage the player. Teleports, noclip,
ladders, authored freezes, and scripted train parenting clear the accumulated
fall state. Leaving those modes still permits damage from a subsequent fall.
The thresholds and maximum health are fields on `PlayerConfig`.

Optional entries in `run3/core/player.cfg` (or user overrides):

```ini
player.death-text=false
player.health-color-effect=true
player.regeneration-delay=5
player.regeneration-rate=2
player.minimum-health-speed=0.55
```

Set `player.death-text=true` to show the death overlay, or regeneration rate
to zero to disable recovery. Minimum health speed is a multiplier from 0 to 1
(exclusive of zero); speed scales linearly back to normal at full health.
The health shader uses the port's translated legacy color-correction material.

## NPCs

`npc_enemy` NPCs perceive and pursue the player, update their goal as the
player moves, and stop translating while attacking in range. Neutral NPCs
retain their scripted behavior. An attack requires an unobstructed ray and
3D distance within `attackAnimDist`: walls, closed doors, and intervening
floors block it. Dead, stopped, parented, AI-disabled, or facial-scripted NPCs
do not attack; dead/frozen/noclip players are not valid targets. God-mode
players remain targets, but take no damage.

Optional NPC XML attributes:

| Attribute | Default | Meaning |
| --- | --- | --- |
| `attackAnimDist` | `130` | Attack reach in map units. |
| `attackDamage` | `10` | Health lost per successful attack. |
| `attackInterval` | `1` | Seconds between attacks. |
| `attackAnimation` | `Attack` | Animation used while in attack range. |
| `attackWindup` | `0.2` | Idle pause before each strike, in seconds. |
| `attackDuration` | `0.45` | Duration of a non-looping strike. |
| `attackBurst` | `3` | Strikes before a longer rest (integer 1–100). |
| `attackRest` | `2.5` | Extra recovery time after a burst. |
| `personalSpace` | `12` | Extra horizontal clearance between NPC bodies, in cm. |

The default `Attack` animation recognizes common `Attack1`, `Attack2`, `attack`,
`Shoot`, `shoot`, and `Fire` aliases. Missing animations retain the existing
warning behavior; damage does not require a particular skeletal clip. Damage
is applied once, 40% into a strike, after its windup. Between strikes NPCs
return to idle; after a burst they rest. Leaving reach cancels a swing without
bypassing recovery. This does not add simulated projectiles.
Cooldowns use elapsed simulation seconds, including throttled NPC updates.
Legacy NPC event 11 (`SetAi`) accepts `0`/`false` to disable AI and `1`/`true`
to enable it. Perception, range and attack settings come from map content;
this change does not convert neutral campaign characters into hostiles.

Skeletal activities crossfade over 0.2 seconds, including interrupted blends;
facial pose tracks retain their independent weights. NPC collision masks include
other NPCs. Navigation tests each proposed movement segment against nearby NPC
bodies plus personal space, waits in idle when blocked, and retries once a second.
Initially overlapping placements may move apart. This is waiting behavior, not
crowd routing around a stationary NPC.

## Checks

Regression cases cover real Bullet drops, jump/teleport/ladder/parenting
exemptions, single-impact damage, god mode, death/revival, wall obstruction,
target movement and height, AI stop/disable, and consistent attack cadence
at multiple NPC update intervals.
