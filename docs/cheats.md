# Cheats

Every cheat is available in the base game and in Title Update 6. Installing Four-Play, Free-For-All or switching Getting
Busy changes content, not the executable: the guest build (`SelectGuestBuild`) is the only thing that selects addresses.

| Cheat | Base | Title Update 6 | Mechanism |
| --- | --- | --- | --- |
| Infinite Health | yes | yes | character damage entry skipped (`822A38D0` / `822CC508`) |
| Movement Speed | yes | yes | walk velocity block scaled (`824FC190` / `8255ED88`) |
| Jump Height | yes | yes | Base: launch velocity of solver `822ECED0` scaled by sqrt(factor). TU6: displacement given to the launch call of solver `8231E980` raised at `8231EAA0` so the same velocity results |
| No Fall Damage | yes | yes | fall damage type skipped in the damage entry |
| Infinite Ammo | yes | yes | firearm clip restored after the fire methods (`823597F8`, `8235D570` / `82390340`, `82394040`); thrown weapons excluded |
| Infinite Grenades | yes | yes | the throw action takes its native keep-grenade branch for the local player (`82310538` / `8234353C`) |
| Infinite Vehicle Health | yes | yes | vehicle damage entries skipped for the driven vehicle |
| Vehicle Speed | yes | yes | engine calc (`8249E808` / `824F1660`): torque scale times the factor, rpm shown to the engine divided by it |
| Agility / Hidden Orbs on Map | yes | yes | orb map overlay hooks |

Free-For-All, Four-Play and Getting Busy use the same hooks as the build they are installed on. Keys to the City is a
gameplay mode of the content and was not separately examined.

## Infinite Grenades

The held grenade is the weapon in the character's secondary equipment slot (`character+6308` Base, `+4308` TU6; the
firearm is in the primary slot). The HUD counts that slot's weapon: reserve (`+1316`) plus clip (`+1312`), through
vtable +1112 Base / +1120 TU6.

The throw action (`82310458` / `82343428`) creates a **new** grenade object from the equipped one, launches that object,
and spends the **equipped** weapon's reserve through vtable +1196 / +1204; with no reserve left it removes and destroys
the equipped weapon. The new object has no owner. Its throw method subtracts its own clip, which is not the player's
inventory.

Before spending, the action tests bit `0x10` of a character byte (`+9038` Base, `+7072` TU6) and skips the spending when
it is set. The hook takes that branch for the local player's throw while the cheat is on, in a single-player session.
It writes no guest memory. The bit itself is not set, because vtable +1192 of every weapon returns it as well, which
would make firearms infinite too and couple the cheat to Infinite Ammo. With the cheat off the game's own test decides.

A throw counts as the local player's only when the action's character (`component+action_character`) is the local
character, the weapon being spent is the one in that character's secondary slot, and it passes the checks below. NPC
throws run the same action and are left alone.

Every guest read and write of the cheat goes through `guest::CheckedMemory` (`src/guest_checked_memory.h`): every page
of the range must be committed with the needed access in the calling guest thread's address space. A grenade is valid
only when its fields are on writable pages and its class is in `thrown_weapon_vtables`. No guest pointer is kept between
frames. Turning the cheat on also fills the held grenade to its profile maxima.

Title Update 6 has a fifth listed class (`820A1DB0`); the Base list repeats its first entry. A class outside the list is
rejected and logged, and is consumed as usual.

### Session log

Every line starts with `GRENADE_CHEAT` and is kept in Minimal logging too:

- the cheat turning on or off, the validated held grenade whenever it changes, and a refill (48 lines per enabling);
- for the first 24 throws of the local player: the equipped and thrown objects with their classes and owners, the count
  before, whether native consumption is skipped, then the reserve, clip and HUD count after it;
- for the first 12 rejected throws while the cheat is on: the action's character, the local character, both objects and
  the reason.

Both throw budgets restart when the cheat is switched.

## Vehicle Speed

The engine method computes torque from the rpm it is given and applies the rev limiter at the engine's maximum rpm:
past it the output torque turns into resistance. That limiter held the vehicle at its native top speed while a torque
increase alone only reached it sooner. The hook divides the rpm the engine sees by the factor, multiplies the
instance's torque scale by it, and puts both back after the call, so the rev limiter and torque curve act at factor
times the wheel speed. The values are per call, so nothing accumulates and the result does not depend on the frame
rate. Other limits (aerodynamic drag, a velocity clamp elsewhere in the physics step, traction) have not been
measured; the actual top speed needs an in-game check.

## Jump Height

Off, 2x, 4x, 6x, 8x, 10x, 15x, 20x, 25x and 30x (`kJumpValues`). Every layer reads the one list: the launcher page, the F10
rows, the saved setting (a value that is not in the list counts as Off), cycling, and `ValueLabel`. Nothing clamps the
factor: the launch velocity is multiplied by sqrt(factor) at the launch solver of the local player's character only, so
30x is a launch velocity of about 5.5 times and an apex 30 times as high. Gravity is not touched.

## F10 menu and in-game overlays

All in-game ImGui text uses the vector font of SDK patch 0181 at a 14 px logical size (12 px before), baked at the
framebuffer density (`io.DisplayFramebufferScale`), so a larger logical size never changes the sharpness. The F10 panel
is `kMenuMinScale` (1.43) times that size (20.0 px, 5% below the earlier 21.1 px) and its width is measured, not fixed: the widest row (a label beside the widest
value that row can show) plus a 0.7 em gap and 1.5 em of padding, or the footer when that is wider, limited to the room
the screen leaves. In English that is about 387 px at the default size (409 px before). Its height (`MenuHeightEm`, 25.96 em: title, 4 headings, 10 rows and both footer lines) is computed too, and when it, the space above the panel and the margin do not fit the display height the whole panel shrinks (`MenuHeightFit`, never below 0.45); session 062 needed about 550 px of a 576 px window and clipped the footer. The Portuguese labels are wider
and the panel grows to fit them instead of clipping. The frame counter is 1/58 of the display height (at least 18 px) at
the corner, with the panel below it, and F2 toggles it for the session; the launcher's saved Hidden or Shown value
decides whether it starts visible.
