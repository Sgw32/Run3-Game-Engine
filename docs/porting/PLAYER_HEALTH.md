# Player health and hostile attacks

Players spawn with 100 health. Damage from NPCs, scripted damage events, and
landings uses the same clamped health pool. Health does not regenerate.
At zero health, movement, inventory use, and attacks are disabled. The death
message offers **R** to reload the current map. Reloading starts a fresh map
instance with full health; it is not a checkpoint restore.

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

The default `Attack` animation recognizes common `Attack1`, `Attack2`, `attack`,
`Shoot`, `shoot`, and `Fire` aliases. Missing animations retain the existing
warning behavior; damage does not require a particular skeletal clip. Damage
is applied directly at attack cadence; this does not add simulated projectiles.
Cooldowns use elapsed simulation seconds, including throttled NPC updates.
Legacy NPC event 11 (`SetAi`) accepts `0`/`false` to disable AI and `1`/`true`
to enable it. Perception, range and attack settings come from map content;
this change does not convert neutral campaign characters into hostiles.

## Checks

Regression cases cover real Bullet drops, jump/teleport/ladder/parenting
exemptions, single-impact damage, god mode, death/revival, wall obstruction,
target movement and height, AI stop/disable, and consistent attack cadence
at multiple NPC update intervals.
