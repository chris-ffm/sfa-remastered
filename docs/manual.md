# Player's manual

A short guide to the game, based on the *Cadet Training Manual* of 1997 and checked against the original program. Menu names follow the English edition. The numeric keypad must be switched on.

## Main menu

New game, load game, missions, settings, network, credits, quit. Esc opens the menu at any time.

- **Missions** repeats every mission already played and contains **Create a mission** (see below).
- **Difficulty** is set under SETTINGS → VIDEO: Plebe, Cadet or Graduate.
- **Keys** are changed under SETTINGS → KEYBOARD: choose a line, Enter, then press the new key. Function keys and the digits 1 to 0 are fixed.

**Saving** is possible only between the missions, at the computer in your quarters. Crew problems you ignore lower your own rating. The port can also store the state of the running mission: Ctrl+F5 saves, Ctrl+F9 restores.

## Bridge

- Change stations with the mouse at the left and right edge of the picture. Leave a station with a click at the lower edge or with Esc. The upper edge opens the captain's log with all messages of the mission.
- F3 switches between bridge and full screen view.
- **Speed:** green bar = ordered, red bar = actual speed, black mark = standstill, left of it backwards.
- **Phasers:** one line per bank, green = full power, blue = disable mode. A missing line at red alert means that the bank is destroyed or has failed. A phaser fires only when its bar is full.
- **Torpedoes:** number left; one lamp per tube that is ready.
- **Radar:** four quadrants, forward at the top. A line above the dot means that the object lies below your plane, a line below the dot that it lies above. Large circles are planets. R changes the range, O shows the mission objectives (white open, green done, red failed), Tab switches to your own damage and that of the target.

**Do not fly into a planet:** the ship is lost.

### Alert levels

| Level | Keys | Effect | Others read it as |
|---|---|---|---|
| Green | A, G | shields down, weapons off | trust |
| Yellow | A, Y | shields up, weapons off | caution |
| Red | A, R | shields and weapons | aggression |

Each level draws more energy. At red alert with heavy damage warp may be impossible.

## Keys

| Key | Action |
|---|---|
| Num 8 / 2, Num 4 / 6, Num 1 / 3 | pitch, turn, roll |
| 1 … 0 | speed: 10, 20, 25, 33, 50, 67, 75, 80, 90, 100 % |
| Num 9 / Num 7, Num 5 | faster / slower, stop |
| Alt, Ctrl | phasers, torpedoes |
| Num 0 / Num , | next / previous enemy target |
| Num + | nearest enemy |
| Num / and Num * | targets that are not hostile, such as buoys |
| V, then 1–8 | aim at a system of the target (red alert) |
| W, then 1 / 2 | automatic ↔ manual aiming of phasers / torpedoes |
| F | disable mode |
| T | tractor beam |
| I | transporter; lowers and raises the shields by itself |
| P | probe |
| H, then 1 / 2 | hail the starbase / the chosen ship |
| Shift+W | warp on the plotted course |
| B, then 1–7 | damage control, power, weapons, communication, science, library, navigation |

Letters are those of the German edition; the keyboard page of the game shows the current assignment. Joystick: calibrate it first under SETTINGS → CONTROLS and switch on USE JOYSTICK. Button 1 fires phasers, button 2 torpedoes.

## Navigation

The map goes from sector to system to planet. Type the name of a system and press Enter; the computer finds the closest match. The course of the next mission objective is always plotted already. **Plot course** warns of courses through a neutral zone. Damage and a ship in tow lower the maximum warp.

## Weapons

- **Phasers** fire faster and farther, are precise and can aim at single systems. In disable mode they switch off engines, weapons and shields without destroying the ship.
- **Torpedoes** do more damage, but fly less far and less precisely. They cannot aim at systems and cannot disable. A near miss still does heavy damage.
- More energy for a weapon means more damage, but leaves less for impulse, tractor beam and warp.
- Automatic aiming needs working sensors.
- **Tractor beam:** the target must be within 2000 units. Heavy or fast targets and damaged systems can prevent towing. A hostile ship in tow can still fire.

## Science and library

- Sensor ranges: **System** (large bodies only), **Short** (about 10,000 units) and **Long** (about 50,000 units). More energy for the sensors extends short and long range.
- Scanning shows mass, speed, course, life signs, weapons, shields and the state of the systems. Other ships may take a scan as hostile.
- **A probe** costs one torpedo. Choose the target on the sector map first, otherwise it flies straight ahead until its energy is used up. Probes do not transmit across sector borders.
- **Library:** type to jump to an entry; cross references are highlighted.

## Engineering

- **Damage control:** sliders distribute the repair teams, lock buttons hold a share. Green = ready, yellow = moderate, orange = heavy damage, red = almost failed, flashing red = out of order, black = destroyed.
- **Power:** damage lowers the efficiency of a system; more energy makes up for it. Without enough energy for **life support** you have limited time to reach the starbase before the crew is lost.
- Switch systems off to free energy, and switch failed ones on again after repair.
- **Emergency power** gives more energy for a short time, but may burn out damaged systems.

## Communication

Choose a ship, base or planet, then **Hail**. Starfleet can always be reached, for advice or to go on with the mission. The current objectives are listed here too.

## Ships

| Class | Crew | Phasers | Torpedo tubes | Shields | Hull | Torpedoes | Remarks |
|---|---|---|---|---|---|---|---|
| Excelsior | 650 | 5 forward, 2 aft | 4 forward, 2 aft | strong | strong | 200 | largest ship, sluggish |
| Constitution (refit) | 611 | 4 forward | 2 forward | medium | medium | 100 | |
| Miranda | 250 | 2 forward, 2 aft | 2 forward, 2 aft | medium | light | 60 | agile, good for mission 1 |
| Oberth | 200 | 2 forward | 1 forward | medium | light | 20 | weakest ship |
| Klingon Bird of Prey | 12 | 2 disruptors forward | 1 forward | medium | strong | – | cloak, does not fire while cloaked |
| Klingon K'Tinga / D-7 | 325 | 4 disruptors forward | 1 forward, 1 aft | medium | strong | – | some with cloak |
| Romulan Warbird | 45 | 2 disruptors forward | 1 plasma forward | medium | very strong | – | cloak; plasma is very strong at close range |

These figures are from the manual of 1997; the ship files of the game decide.

## The first two missions (spoilers)

**Mission 1, target practice:** choose the Miranda in the briefing. Shift+W to S1222, red alert (A, R). Destroy the mines from a distance (Num +), they explode when you come close. Disable the control ship (F, then phasers). Starfleet sends you to S1622: destroy the mines, disable the second control ship and take it in tow within 2000 units (T). Warp to the starbase, H, 1.

**Mission 2, routine:**

1. Warp to Huron, target the wreck of the probe (Num / or Num *) and launch a replacement (P).
2. Follow the Khyzag to Onyx. At yellow alert catch the probe in front of the planet with the tractor beam, then H, 1.
3. Release the buoy at a safe distance and at standstill (Num 5).
4. Pursue the Khyzag, hail it within 10,000 units (H, 2). Red alert, disable mode, fire until it hails you. Hail back and demand its surrender; it follows you to the starbase.
5. Catch the buoy again, plot a course to Huron (B, 7) and release it at standstill in the artefact field, within 2000 units.
6. Return to the starbase, H, 1.

## Create a mission

1. Choose ships from the list on the right and add them to the upper or lower team. A click on a ship in a team removes it. At most **8 ships in total**, distributed as you like.
2. After 8 ships or "Continue", choose your own ship.
3. You start with your escorts in front of a starbase. The course to the Onyx system is plotted; there the enemy is waiting.
4. Hail your escorts to give orders: attack my target, attack another target, follow me, leave.
5. The mission ends when all enemies or your own ship are destroyed.

## Network

The original offered IPX, modem and serial cable; the port uses TCP/IP instead. One player hosts the game, the others join; everyone enters a call sign that is unique in the game. The host chooses the scenario, then ships or teams. In the waiting room and in the game Enter opens the chat and sends, Esc discards. **This part of the port is still in progress.**
