# Local co-op (two-player proof)

This is the first playable slice of couch co-op: a second controller plays its
own hero in the same game, on the same screen, while pad 1 keeps every normal
control. It is a proof, not the finished couch game; the limits below are real.

## Installing

Install DevilutionX Couch Co-op from the Warpzone launcher (Linux, Steam Deck, Windows, macOS,
Android).
The launcher finds your own `DIABDAT.MPQ` (or the shareware `spawn.mpq`), hands it to
the game where it is, and keeps the game up to date by itself. Saves and settings stay
in DevilutionX's usual places and are never touched by an update.

Without the launcher, unpack the release `.tar.gz` anywhere and run
`diablo-splitscreen/diablo-splitscreen.sh` (Linux, Steam Deck), or unpack the zip and
run `diablo-splitscreen\devilutionx.exe` (Windows), or unpack the macOS archive and open
`DevilutionX Couch Co-op.app` (the first time with right-click → Open, as it is not notarized),
with your MPQ where DevilutionX looks for it. Such an install does not update itself.

The game itself sends nothing about crashes. The Warpzone launcher can send crash
reports if you turn that on in its settings (it is off by default).

## How to play

1. Start **Multi Player → Offline**, create a game and pick pad 1's hero as usual.
2. In the game, press any button on pad 1 first. The first pad pressed is pad 1.
3. Press **Start on another controller**. A join panel opens on the shared screen
   with that controller's hero choices: every saved hero that is not already
   playing (pad 1's hero and other guests' heroes are left out), then a new
   level-1 hero of each class this game data allows. Choose with the stick or
   D-pad, **A** joins, **B** cancels and gives the controller back. Nothing
   pauses while a pad chooses. Up to three extra controllers can join this way.
4. To leave, press **Start on the guest's controller**: the guest's line at the
   top asks "leave the game?". **A** leaves, **B** (or Start again) stays. The
   hero becomes free to pick again and the controller is released.

A new hero is called "Player 2" (3, 4 by seat; "Player 2 (2)" and so on if a
saved hero already has that name) and gets a save slot of its own right away, so
next time it is in the join list like any other saved hero. Each guest keeps its seat
(P2, P3, P4) and its panel position for as long as it plays, even when another
guest leaves.

Guest controls:

| Button | Action |
|---|---|
| Left stick / D-pad | walk |
| A (hold) | attack the nearest monster, otherwise pick up a nearby item; in town next to a townsperson, talk to them (quests, gossip, a merchant's shop) |
| X | cast the selected spell at the nearest monster (or straight ahead): a learned spell, the class skill, the staff's charges or a scroll from the pack or belt; Heal Other goes to the nearest hurt hero, Resurrect to the nearest fallen one |
| Y | select the next thing X can cast (skill, spells, staff charges, scrolls) |
| B | drink a potion from the belt (life first if hurt, then mana) |
| Back | open or close the guest's own inventory |
| Start | ask to leave the game (A leaves, B stays) |

## The guest's inventory

Back on a guest's controller opens that guest's own inventory panel on the
left of the screen (a second guest's panel opens beside it). Pad 1's inventory
keeps opening on the right as before, and any number of panels can be open
at the same time. Nothing pauses: monsters keep moving and fighting, and every
other player keeps walking, fighting and casting while one sorts their pack.

| Button | In the guest's inventory |
|---|---|
| Left stick / D-pad | move the guest's own slot cursor (hold to repeat) |
| A | wear the selected item (swapping out what it replaces), take off a worn item, or use a potion, elixir, book or scroll |
| Y | move the item between the pack and the belt |
| X | drop the item on the ground in front of the hero |
| B or Back | close the panel |
| LB or RB | turn the panel's pages: items, character sheet, spellbook |

The panel shows the guest's own equipment, pack and belt (the row under the
panel), the name of the selected item and these buttons. While the panel is
open the guest's hero stands still; the stick steers the cursor instead.

On the character sheet the guest sees its own hero's stats. When the hero has stat
points to spend (after a level up; the guest's line at the top of the screen says so),
**Up/Down** pick strength, magic, dexterity or vitality and **A** adds one point.
**LB or RB** turn to the other pages, **B** or **Back** closes the panel. As with the
inventory, nothing pauses and pad 1's own character sheet is separate.

The third page is the guest's own spellbook (the hero's skill, learned spells and staff
charges, with level, mana and damage). **Up/Down** pick an entry, **Left/Right** turn the
book's page, **A** readies the entry for X; a gold border marks what X casts now. Pad 1's
spellbook and readied spell are separate. Scrolls are not in the book: Y reaches them.
When the last scroll is read or the staff runs dry, X readies the next thing it can cast.

The guest's life, mana and selected spell (with staff charges or scroll count) are shown
at the top of the screen.

## Merchants

In town, a guest standing next to Griswold, Adria, Pepin, Wirt or Cain presses **A**: that
merchant's shop opens in the guest's own panel, with the guest's own gold. Nothing pauses,
and pad 1 (in its own store or not) and the other guests keep playing and shopping.

| Merchant | What a guest can do |
|---|---|
| Griswold | buy basic and premium items, sell weapons and armour, repair |
| Adria | buy, sell potions, scrolls, books and staves, recharge staves |
| Pepin | heals the guest when it visits; buy potions and scrolls |
| Wirt | pay 50 gold to see his item, then buy it |
| Cain | identify magic items for 100 gold |

**Up/Down** pick a row, **A** chooses it, and a purchase, sale or service asks once more:
**A** again carries it out, **B** says no. **B** goes back to the merchant's menu, and on
the menu **B** (or Back) leaves. Prices are the ones pad 1 pays. A bought item is worn if
it fits an empty place, otherwise it goes to the belt or the pack; red names are items the
hero cannot use yet. Gold comes from the guest's pack only (the stash is pad 1's).

The town's stock is shared: an item one player buys is gone for everyone. A guest's
question ("Buy it for ... gold?") stays with its item even when the list moves under it,
and ends with "That item is gone" if somebody else bought it first; nothing is paid. When a
guest buys from a list pad 1 has open, pad 1's list is shown again as it is now, and a
question pad 1 had not yet answered is dropped (nothing paid). Premium items that are
sold are replaced for pad 1's hero level, as the stock always follows pad 1.

## Talking to the townspeople

**A** next to any townsperson talks to them for the guest, exactly as pad 1 talks: quests
start and quest items are handed in from the guest's own pack (the Magic Rock and the
Anvil of Fury to Griswold, the Tavern Sign to Ogden, the Black Mushroom to Adria, ...), and the reward lies on the
ground for whoever picks it up. Quest progress is the party's, as in any multiplayer game.

What the townsperson says appears in the guest's own panel, never on pad 1's screen: the
stick scrolls it, **A** or **B** closes it. When there is no news, the merchant's menu (or
Ogden's, Gillian's and Farnham's) opens with **Talk to ...**: the quests that person speaks
about and their gossip, as pad 1's talk menu has them. The spoken voice plays for everyone
(one voice at a time, as in the game). Gillian's storage is pad 1's stash and is not offered
to guests.
Unplugging any controller (pad 1's or a guest's) **pauses the game for everyone** on the
pause screen, which says whose controller is gone. Nothing moves until somebody plays on.
Press **Start on any free controller** (the same one plugged back in, or another) to take
the empty seat with that hero; nothing the old controller held carries over. **A** (or Esc)
plays on; a seat left without a controller then waits, its hero standing, until Start on a
free pad takes it (the lowest seat first). On the pause screen, **RB** (P) lists the
players: left/right changes the selected player's account, **X** (R) removes a guest's seat
(the hero is saved first). A waiting hero can still be hurt by monsters and follows pad 1
between levels.

## Warpzone accounts and heroes

Every controller plays with its own Warpzone account. The join panel's first line is the
account: **LB/RB** cycle through every account on this machine that nobody else in the game
uses, then *No account* (plays, but is not synced), *Enter link code* (a code made on your
other device adds that account here) and *New account* (a name typed on the on-screen
keyboard: stick or d-pad moves, A types, B deletes, Y shifts, Start finishes). New accounts
work offline; their name is claimed when the server can be reached. Pad 1 and the keyboard
play with the account the launcher started the game for (else the launcher's current
player).

**Player 1's account owns the save data**: the heroes in the hero selection and join list,
the stash, and the game's own options (gameplay settings, key and controller bindings, chat
messages, the last hero) are that account's, in its Warpzone save folder. Display, sound,
language, controller setup, network and mods are the machine's and the same for every
account. To switch, open the players page (the warp menu's **RB**/P, or *Players* in the
game menu), choose player 1's account with left/right and press **A** (Enter): the game
saves, returns to the main menu and from then on uses the new account's heroes and
options (the launcher follows it as its current player). Guests change their account there
at once. The heroes, stash and diablo.ini of versions before 0.2.2 are copied once to the
first account that starts this version; the originals stay in the old folder.

The account remembers the hero it played last and selects it when you join. After playing
(when a guest leaves, or when the game is left through the menu) each hero is offered for
upload to its account: **A** uploads, **B** not now, **Y** always (on every machine of that
account). Heroes of the account that this machine does not have, or has an older save of,
appear in the join list "from your account"; picking one downloads it. A local save it
replaces is kept next to it as `<save>.before-cloud-<time>`.

## Warp mode and the warp menu

The launcher's **Warp** button (or *Start games in warp mode*) starts the game straight into
an offline co-op game: Diablo or Hellfire, the difficulty and pad 1's hero as the same
players had them last time; with no earlier game the hero menu opens first. The other
players of the group join with Start, already set to their account and hero (at once, on
the controller the launcher handed over). In warp mode **Start or Esc opens the warp menu**:

| Controller | Keyboard | |
|---|---|---|
| A or Start | Esc or Enter | play on |
| Y | M | change difficulty or game (for the next warp; Nightmare needs pad 1 at level 20, Hell at 30, as in the game menu) |
| X | G | switch every player to another Warpzone game |
| RB | P | players: accounts, remove a seat |
| B held | Q held | quit to the main menu (heroes are saved and offered for upload) |
| Back | O | the game's own options menu |

The menu shows a tile per player: hero, level and class, account and controller.

## Launcher settings

Started from the Warpzone launcher, the game takes the launcher's common settings: display
mode (fullscreen or windowed), vsync, music and effects volume (master × music / effects)
and language. `DEVILUTIONX_OWN_SETTINGS=1` keeps the game's own settings instead.

## Shared camera

With a guest in play the camera centres on the middle of every living hero on the
level, not on pad 1. Any hero, pad 1 included, may walk as far as the screen allows;
a step that would push the party wider or taller than the screen is refused like a
step into a wall (the hero stands, a mouse path is dropped). Walking back towards the
others is always allowed. The room is the window less a sprite's width at the sides,
a sprite's height at the top and the control panel at the bottom; at 1280x800 that is
about 18 tiles across. Fallen heroes do not count. Without guests the camera is
upstream's, unchanged.

## What is isolated

- The guest's pad is claimed: none of its buttons, sticks or triggers reach pad 1
  (no menu, no inventory toggle, no held attack, no camera movement).
- Pad 1's open inventory, character sheet or spellbook never stops the guest:
  the world keeps running and the guest keeps walking, fighting and casting.
- The guest's commands are parsed with the guest as sender, through the same
  command handlers as any multiplayer player. Damage taken, experience, kills,
  spell mana and item pickups go to the guest's own hero.

## Known limits of this slice

- **Guests are saved like pad 1's hero:** level, experience, stats, gold, items
  and spells are written to the guest's own save whenever pad 1's hero is saved
  (changing level, once a minute, quitting) and when the guest leaves. A guest
  only ever writes its own slot, never pad 1's; a slot that already holds any
  file is never given to a new hero. With all 99 slots full a new guest hero
  plays unsaved (a message says so). As in any multiplayer game, the dungeon
  and quest state are not saved, only the heroes.
- Guests have their own inventory, character sheet (stat points included),
  spellbook, merchants (buy, sell, repair, recharge, identify) and talks with the
  townspeople (quests, quest turn-ins, gossip). Heal Other and Resurrect from a guest
  go to the nearest other hero who needs them (pad 1 included; nobody: the hero says
  so and keeps the mana), and a guest's Golem is its own. Spells that need a cursor or
  act for pad 1 (identify, repair, telekinesis, town portal, ...), as spell, scroll or
  staff, and oils are pad 1 only.
- A guest moves items with buttons, not by picking them up onto a cursor: items
  go to the first free place in the pack, and gold cannot be split.
- The guest's panel uses pad 1's class artwork for its background, and the
  mouse does not interact with a guest's panel.
- A guest does not use stairs or portals: the guest follows pad 1 to every level.
- A guest falls as pad 1's hero does in multiplayer: killed by a monster or trap it drops
  its worn gear and half its gold (not on level 16). Resurrect from any player (pad 1's
  spell cursor, or a guest's) raises it with 10 life; otherwise it gets back up with full
  life when the party changes level. Pad 1's own death is upstream's (Resurrect from a
  guest, or restart in town).
- Guests exist only in offline games, never in network games.
- Tested with virtual SDL controllers only. Physical controllers and the Steam
  Deck still need a real test.
- Uploading and downloading heroes needs the Warpzone server; offline the game plays on
  and offers the upload again next time. The hero menu of pad 1 (outside warp mode) lists
  only this machine's heroes; a pad 1 hero from another machine comes over through warp
  mode or by joining with it as a guest once.
