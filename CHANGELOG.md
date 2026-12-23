# DevilutionX Couch Co-op — what's new

Player-facing changes, newest first. The release notes in the Warpzone launcher and on
GitHub are taken from here, and the game shows them once after an update. Upstream
DevilutionX's own changelog is docs/CHANGELOG.md.

## 0.3.0

- Diablo Splitscreen is now called DevilutionX Couch Co-op, after the engine it builds on.
  It is open source on GitHub (warpzone-gg/gamefork-devilutionx) and free for everyone on
  warpzone.gg, without an invitation.
- New: a version for macOS (Apple Silicon and Intel Macs).
- The game now connects to the public warpzone.gg. Your heroes and settings stay where
  they are.

## 0.2.9

- Diablo Splitscreen now runs on Android phones and tablets too, installed and updated by
  the Warpzone app. Play with touch (DevilutionX's on-screen controls) or with
  controllers; up to four controllers share the screen as on the PC.
- On first start the app asks for your DIABDAT.MPQ (or offers the shareware data). The
  file picker opens in the Download/Warpzone/diablo-splitscreen folder, where the Warpzone
  app puts game files sent from your other devices.
- From DevilutionX: the end cinematics can be skipped with a controller.

## 0.2.8

- Players 2 to 4 can now use Identify, Repair and Staff Recharge, from a spell, a skill or
  a scroll: when it is cast, that player's panel opens on their items and A picks the
  item. The warrior's Repair and the sorcerer's Recharge skills now work for guests too.
- Guests can use oils (Hellfire) the same way: use the oil in the panel, then press A on
  the item it should go on. B cancels; as for player 1, the scroll, mana or oil is then
  used up.
- A sorcerer who joins as a guest starts with a fighting spell ready, not Recharge.

## 0.2.7

- Players 2 to 4 can now cast Heal Other and Resurrect: X heals the nearest hurt hero or
  raises the nearest fallen one, player 1 included. If nobody needs it, nothing is cast.
- Player 1's Resurrect now raises a fallen guest too, and a guest's Golem fights for that
  guest.
- A guest who falls now drops its equipment and half its gold like player 1 does, as in
  any Diablo multiplayer game. Pick them up again after getting back up.

## 0.2.6

- Players 2 to 4 can now talk to the townspeople: in town, stand next to anyone and press
  A. What they say appears in that player's own panel, so player 1 keeps playing.
- Guests can start quests and hand in quest items themselves, such as the Magic Rock to
  Griswold or the Black Mushroom to Adria; the reward appears on the ground as usual.
- Every merchant's menu, and Ogden's, Gillian's and Farnham's, now has "Talk to ..." with
  the quests that person knows about and their gossip.

## 0.2.5

- Players 2 to 4 can now shop on their own: in town, stand next to Griswold, Adria, Pepin,
  Wirt or Cain and press A. The merchant's shop opens in that player's panel, with that
  player's own gold, while everyone else keeps playing, shopping or fighting.
- Guests can buy (including Griswold's premium items and Wirt's special item), sell,
  repair, recharge staves and have Cain identify their items, at the same prices player 1
  pays. Pepin heals a guest who visits him.
- Every purchase asks once more before it happens. If another player buys the item first,
  nothing is paid and the shop says the item is gone.

## 0.2.4

- Players 2 to 4 now have their own spellbook: in a guest's panel (Back), LB and RB turn
  between the items, the character sheet and the spellbook. Pick a skill, spell or staff
  charge and press A, and X casts it from then on. The game keeps running for everyone.
- X on a guest's controller can now also read scrolls from that hero's pack or belt and
  use the charges of the staff in its hands; Y goes through all of them. The line at the
  top of the screen shows the staff's charges and how many scrolls are left.
- A guest's spell no longer fails while player 1 has an item or a spell cursor in hand.
- Includes the latest DevilutionX improvements, among them several shrine, item and
  multiplayer fixes.

## 0.2.3

- Players 2 to 4 can now spend their stat points. In a guest's inventory (Back), RB or
  LB turns to that hero's own character sheet: Up and Down pick a stat, A adds a point.
  The game keeps running for everyone while the sheet is open.
- A guest's line at the top of the screen shows when that hero has stat points to spend.

## 0.2.2

- Every Warpzone account now has its own heroes, stash and game options (gameplay
  settings, key and controller bindings, chat messages). Player 1's account decides which
  ones are used: the player chosen in the launcher, or the account picked for player 1.
- Display, sound, language and controller setup stay the same for everyone on this
  machine.
- Your existing heroes, stash and options are copied to the first account that plays
  this version; the old files stay where they were.
- To play as another account, open the players page (RB or P in the warp menu, or
  Players in the game menu), pick player 1's account with left and right and press A or
  Enter: the game saves and returns to the main menu, and from then on the hero selection
  shows that account's heroes.
- Leaving a warp mode game through the warp menu now returns to the main menu. Before, it
  could land on a game list that crashed when a game was created there.

## 0.2.1

- The first time a new version starts, the game shows what changed since the version you
  played last (this list). Up and Down scroll, A or Enter continues. It appears once per
  version, also before warp mode, and never again after that.
- Gameplay is unchanged from 0.2.0.

## 0.2.0

- Every controller plays with its own Warpzone account: when a controller joins, LB and RB
  choose the account (every account on this machine, a link code from your other device,
  or a new one typed on the on-screen keyboard). New accounts work offline too.
- Your hero follows your account: after playing, the game asks whether to upload it
  (A upload, B not now, Y always). On another machine the hero then shows up in the join
  list, and picking it downloads it. A save it replaces is kept as a backup.
- The account remembers your last hero and selects it when you join.
- Warp mode: the launcher's Warp button (or its "Start games in warp mode" setting) starts
  straight into an offline co-op game with the heroes your group played last, without any
  menus. The other players join with Start, already set to their account and hero.
- In warp mode, Start or Esc opens the warp menu: who plays which hero with which account,
  change difficulty or game for the next warp (Y), switch to another Warpzone game with
  everyone (X), manage players (RB), quit to the menu (hold B). Back opens the game options.
- If a controller is unplugged, the game now pauses for everyone. Start on any free
  controller takes the empty place, A plays on, and the players page can remove the seat.
- Button hints show real controller buttons in the right shape and colour for your pad.
- Started from the launcher, the game uses the launcher's display mode, sound and music
  volume and language.

## 0.1.10

- Hellfire: if you own Hellfire as well (GOG's Diablo includes it), the game asks at
  start whether to play Diablo or Hellfire. The launcher finds Hellfire's files next to
  your DIABDAT.MPQ, or on their own. In Hellfire, every player who joins with Start can
  pick the Monk or a Hellfire hero, and the Hellfire dungeons, quests and items are there.
- Hellfire heroes are saved separately from Diablo heroes, as in the original.
- Without Hellfire's files nothing changes: you play Diablo as before.

## 0.1.9

- Crash reports now also work on Windows: if the game crashes there, it sends the same
  short anonymous note as on Linux (version, platform and what failed, nothing else).
- If the game ended unexpectedly last time (a crash, the process was killed, the power
  went off), it says so with one such note the next time it starts. Quitting normally,
  or closing it from Steam or the launcher, sends nothing.
- `DEVILUTIONX_NO_REPORT=1` still turns all of this off.
- Gameplay is unchanged from 0.1.8.

## 0.1.8

- Diablo Splitscreen now comes through the Warpzone launcher: install it there, and
  the launcher keeps it up to date by itself on Linux, Steam Deck and Windows.
- The launcher finds your DIABDAT.MPQ (or the shareware spawn.mpq) and the game uses
  it where it is; nothing is copied.
- The game itself plays as in 0.1.7: up to four controllers on one shared screen,
  Start on a free controller joins with a saved or new hero, Back opens a guest's own
  inventory while everyone else keeps playing, guest heroes are saved, and an
  unplugged guest waits until any free controller presses Start.
- Still missing for guests: character sheet, spellbook and shops; guests follow
  pad 1 between levels.
- The Windows version is now built differently and has not yet been tried on a Windows
  PC: if it does not start for you, please say so through the launcher's feedback.
- If the game crashes, it sends a short anonymous note (version, platform and what
  failed, nothing else) so the problem can be fixed. Set `DEVILUTIONX_NO_REPORT=1` to
  turn that off.

## 0.1.7

- Linux and Steam Deck installs made with the installer updated themselves from the
  old download page. (Replaced by the Warpzone launcher in 0.1.8.)

## 0.1.6

- An installer for Linux and Steam Deck, with a menu entry and a Steam shortcut.

## 0.1.5

- Guest heroes are saved: each guest has their own save slot, written along with
  player 1's and when the guest leaves. New guest heroes get a free slot.

## 0.1.4

- Unplugging a guest's controller no longer ends their game: the hero waits, and
  Start on any free controller takes the seat back.

## 0.1.3

- One shared camera that keeps every living hero on screen.

## 0.1.2

- A join panel: Start on a free controller lets you pick a saved hero or make a new
  one of any class; Start on a guest's controller asks to leave.

## 0.1.1

- Every guest has their own inventory: Back on the guest's controller opens it while
  monsters and the other players keep going. A wears or uses, Y moves between pack and
  belt, X drops, B closes.

## 0.1.0

- First test build: Start on a second controller joins a local multiplayer game with
  its own hero. Walk, fight, cast and pick up items independently of player 1.
