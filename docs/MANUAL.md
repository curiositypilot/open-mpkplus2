# OPEN MPK4 manual (firmware 40.04)

**SHIFT** means holding SHIFT while you press the control. "Held" means keep the first control down while you use
the second. Every SHIFT function is the one printed under the control on the panel.

---

## 1. The idea

- The **keys** always play the notes of a scale, so nothing sounds wrong.
- The **pads** play the 8 chords of that scale (or of a *style*), coloured by what they do: home, away, tension.
- The **looper** holds a pattern of **8 tracks**. Each track has its own MIDI channel and output (USB, DIN or both),
  so each track is an instrument: a DAW track, a hardware synth, a channel of a sequencer like the Hermod+.
- The keys, pads and arp always play and record into the **active track**. Switching tracks switches instruments.
- **MIDI effects** shape what you hear without changing what was recorded. Each track has its own: its effect
  settings and the effect its mod wheel plays travel with the track (and are saved with the pattern); key, scale and
  style are shared by all tracks.
- 8 **patterns** live in the unit and switch at the end of the loop. A **song** chains them.

## 2. Control layout

| Control | Press | With SHIFT | Held + another control |
|---|---|---|---|
| **STOP/PLAY** | Play from the start / stop. While a recording is armed: start recording | CONTINUE from where it stopped | |
| **REC** | Record onto the active track, adding to what it has (stopped: arm, the first note or PLAY starts the loop). Again: stop recording, the loop plays on | CLEAR: empty the active track (UNDO brings it back) | |
| **OVERDUB** | Record onto the active track from the next bar line (stopped: arm, as REC). Again: stop / disarm | AUTOMATION: record knob CCs, pitch wheel and pedal on/off | |
| **UNDO** | Undo the last take or edit (while recording: empty this pass) | REDO | |
| **LOOP** | Show the loop length; closes the menu | GLOBAL: the menu at its GLOBAL tab (again: closes it) | + encoder: loop length in bars (½ to 16). + slot pad: add that pattern to the song |
| **−  /  +** | Active track down / up, shown big on the screen. In step edit: the pads' page of 8 steps. In the menu: the tabs (see 11) | Pattern down / up, switching at the end of the loop (at once when stopped) | |
| **Encoder turn** | Browse on the current screen (see 3) | In step edit: the track's length in steps | |
| **Encoder push** | HOME ↔ TRACKS; on STEP: step on/off; in the menu: edit / run the row | | Push held + pad 1-8: jump to track 1-8 |
| **BANK A/B** | Pads: chords (A) ↔ pattern slots (B) | | |
| **PLUGIN/DAW** | Knobs send CC 24-31 on the active track (and record as automation) / back to music | USER PRESETS: song on/off | |
| **ARP** | Arp on/off | CONFIG: the menu at its ARP tab | + knobs: the printed labels (below). + encoder: arp mode. + key 1-8: division |
| **LATCH** | Latch on/off: notes go on sounding after you let go (the arp's, or with the arp off the keys and chord pads; see 5) | FULL LEVEL: every note at velocity 127 | |
| **NOTE REPEAT** | Held pads repeat at the repeat rate | CONFIG: the menu's ARP tab at the repeat rate | + key 1-8: repeat rate (1/4 … 1/32T) |
| **TAP TEMPO** | Tap the tempo | METRONOME on/off | |
| **OCT − / OCT +** | Keys octave down / up; both: back to 0 | OCT −: PROG EDIT (the menu at its TRACKS tab). OCT +: SAVE (next slot pad gets a copy of the pattern) | |
| **Pads** | Chords / notes / CC / program change (SHIFT + pad 2-5) | Printed labels, below | |
| **Keys** | Notes of the scale | Printed labels, below | |
| **K1-K8** | Music layer (below) | Effects layer (below) | |
| **Mod wheel** | The active track's effect (each track its own; a new pattern's tracks: GLIDE; see 9) | Move it while SHIFT is held: pick the active track's effect (let go of SHIFT: it plays at once) | |
| **Pitch wheel** | Pitch bend on the active track | | |
| **Pedal** | Sustain (CC 64) on the active track | | |
| **SHIFT + UNDO at power-up** | Update mode (the Akai bootloader; always works) | | |

### Knobs

| Knob | Music layer | SHIFT: effects | ARP held (printed) | STEP edit |
|---|---|---|---|---|
| K1 | Key | Pitch drift (±0-7 scale steps) | DIVISION | Note |
| K2 | Scale or style (one list: scales, then styles) | Scale shift of the loop (−7…+7) | SWING (50-75 %) | Velocity |
| K3 | Pad voicing (chord pads only: single keys have no voicing; shown as PAD) | Spiral echo (0-7 repeats) | MODE | Gate |
| K4 | Octaver | Strum (0-60 ms) | OCT (1-4) | Probability |
| K5 | MIDI channel of the active track | Trance gate (8 patterns) | LATCH | Ratchet (1-8) |
| K6 | Shadow harmony | Ratchet (1-4 repeats) | SYNC (follow MIDI clock / internal) | Accent |
| K7 | Loop length (½, 1, 2, 4, 8, 16 bars) | Stutter (¼, ⅛, 1/16, 1/32 slice) | GATE (5-100 %) | Track swing |
| K8 | Tempo | Loop speed (half, normal, double) | BPM | Tempo (as the music layer) |

Every turn shows the value big on the screen for a moment (the knob ring and its number). The octaver, the shadow
and the SHIFT layer's effects (drift to ratchet) are the **active track's own**: they show and change that track's
values; switch track and the knobs edit the other track's. Stutter and loop speed (K7, K8) act on the whole loop.

**Feel.** Turned slowly the knobs are exact: a value from 0-127 (or tempo, gate) moves one per click of turn (about
2°), a short list needs a bit more turn per entry (the 12 keys about 10°, an on/off switch about 25°), so lists step
one entry at a time and a brushed knob does not jump. Turned quickly they speed up, up to 6 times, so a fast turn still
crosses a long range.

### Keys with SHIFT (labels printed above the keys)

| Keys (left to right) | Function |
|---|---|
| 1-8: **1/4 … 1/32T** | Arp division |
| 9-14: **UP, DOWN, EXCL, INCL, ORDER, RAND** | Arp mode. The same key again: ScaleWalk, Converge, Bounce, Pinky, Thumb, Down/Up |
| 15: **CHORD** | Arp plays the held chord on every step |
| 16-19: **OCT1-OCT4** | Arp octaves |
| 20: **SWING** | Arp swing, steps through 50, 55, 57, 59, 61, 64, 67, 71, 75 % |
| 21: **PATTERN** | Generate: a new idea on the active track (chords on a Euclidean rhythm plus a melody), then plays |
| 22: **EDIT** | Step edit on / off |
| 23: **MUTATE** | Varies about 15 % of the active track's notes (pitch, timing or velocity) |
| 24: **FREEZE** | Stutter hold on / off: repeats the current slice (the K7 stutter length, else ⅛) |
| 25: **SYNC** | Clock: follow MIDI clock / internal |

Generate, mutate and every edit are takes: UNDO takes them back.

### Pads with SHIFT (labels printed on the pads)

| Pad | Label | Function |
|---|---|---|
| 2 | PROG CHNG | Pads send program change 1-8 on the active track |
| 3 | CC# | Pads send CC 16-23 (127 on press, 0 on release) on the active track |
| 4 | NOTES | Pads play notes 36-43 (drums) on the active track |
| 5 | CHORDS | Pads play chords (the default) and the encoder picks the **chord style** |
| 6 | CHORDS CONFIG | The encoder picks the **chords of a plain scale**: triads, 7ths, 9ths, add9, sus2, sus4, 6ths, 11ths, power, 4ths |
| 7 | SCALES | The encoder picks the **scale** |
| 8 | SCALES CONFIG | The encoder picks the **key map**: Spread, White keys, Chromatic |

A push of the encoder brings it back to the combined scale-or-style list.

## 3. The screen

**At power-up** (1.2 s) the screen plays the boot animation in the current theme: dots drift in like static and
assemble the OPEN MPK4 logo, a playhead sweeps across it while the pads light in the same wave, column by column,
then the logo dissolves dot by dot into HOME. The unit is ready from the first moment: USB and MIDI start at once and
the knobs, wheels and pedal work during it. **Any key, pad or button press skips it** and does nothing else (no note,
no chord, no transport), so the first note you play is one you meant; its release is ignored too.

The screen follows what you do:

| Screen | When |
|---|---|
| **MENU** | The menu is open (PROG EDIT, CONFIG or GLOBAL) |
| **STEP** | Step edit is on (SHIFT + EDIT) |
| **ARP** | ARP is held, or the arp is on and playing (and 1.2 s after its last note) |
| **Wheel effect** | The mod wheel moves (and 1.5 s after), or GLIDE is still easing; over any screen, the picker while SHIFT is held and the wheel moved. The top line names the effect |
| **CHORD** | You play chord pads (and 1.2 s after) |
| **HOME** / **TRACKS** | Otherwise; the encoder push switches between them |

- **HOME**: the key big, the scale and the style (or chord kind), the active track and channel, what you play right now
  (the chord and its notes, or the notes of the keys you hold), the bar ring of the loop, the 8 pad chords as numerals.
  Encoder: the scale-or-style list (or what SHIFT + pad 5-8 picked).
- **TRACKS**: the 8 tracks as lanes of 32 steps; mute and solo marks; the active track's channel, output and length
  below. Each lane lights the note under its own playhead and the line is the active track's: a track of another
  length keeps its own place (polymeter), exactly where its notes play. Encoder: active track. **Pads: mute track 1-8;
  SHIFT + pad: solo.**
- **CHORD**: chord name, numeral, quality, a suggested next chord (the one a fifth below, if a pad has it), the notes
  on a 2-octave keyboard.
- **Wheel effect**: each effect's own view (see 9), the wheel position as the WHL value.
- **STEP**: the bar of 16 steps holding the pads' 8, pitch bars, probability (dithered), ratchets (split), accents,
  the playhead. On top: the steps the pads edit and the track length ("9-16/32"), a dot per page of 8 (the current one
  lit); a line marks the pads' 8 steps. Nothing is drawn past the track's end.
- **ARP**: the notes of one arp cycle as a ladder in octave bands, the note playing now.
- Top line: screen, active track, the clock state (INT / EXT / WAIT, see 10), the recording dot, beat dots, the tempo
  as played. Bottom line: four values in
  the order of the knob columns. The mod wheel position shows as a thin bar on the left edge (dim while it does not
  drive the effect yet).
- Themes (menu THEME): EMBER (default), OP NEON, LCD OLIVE, AMBER, PAPER, DMG, PHOSPHOR. The pads and buttons take
  the theme's colour.

## 4. Sound: key, scale, style

- **Scales.** The keys play the scale. Pads 1-7 play its chords (I to VII), pad 8 the I chord higher. The chord kind
  is the SCALE CHORDS setting (SHIFT + pad 6 or the menu).
- **Styles.** 53 styles of 8 chords each (pop, emotional, jazz and soul, retro and electronic, world). The keys play
  the style's scale; every chord uses only notes of that scale.
- **Key maps.** Spread (default): every key plays the next scale note, the middle key is the root. White keys: white
  keys walk the scale, black keys add a third above. Chromatic: a normal keyboard.
- **Octaves.** OCT − / OCT + for the keys (both: reset). The pads' octave is in the menu (PAD OCTAVE).
- **Changes are heard at once.** What you hold always plays the settings as they are now: change the key, scale,
  style, scale chords, pad voicing, key map, an octave, the octaver, the shadow, the drift or the mod wheel while
  holding keys or chords (or with the arp running or latched) and the held notes move to it right away; no need to
  play them again. Only the notes that change move (a note-off, then the new note at the velocity you played); notes
  that stay keep sounding. The looper still records what you played, not the change.

## 5. Tracks, looper, patterns, song

- **Tracks.** − / + or push held + pad picks the active track; the screen shows its number and name big. Track n
  starts on channel n and both outputs. Channel: K5 or the menu. Output (USB, DIN, both), mute, solo, length
  (polymeter) and swing: the menu's TRACKS tab.
- **Recording.** REC records onto the active track and always adds: every pass is a take you can UNDO, so ideas pile
  up fast. REC again stops recording and the loop plays on. When stopped, REC (or OVERDUB) arms: the first note (or
  PLAY) starts the loop on its first beat and the recording with it, so that note sits exactly on the loop start.
  OVERDUB while playing arms a punch-in: recording starts on the next bar line (the LED blinks until then). SHIFT + REC
  clears the active track (one take: UNDO brings it back). Recording follows the active track: switch tracks while
  recording and the next notes go to the new one, while every other track keeps playing. The record quantize grid is
  in the menu's TRACKS tab (QUANTIZE). SHIFT + OVERDUB records automation: knob CCs (PLUGIN/DAW layer), the pitch
  wheel, the pedal and CC pads; a lane you move is rewritten for that pass.
- **Undo.** UNDO / SHIFT + REDO step through the last 16 takes and edits (recording passes, step edits, clear,
  generate, mutate).
- **Loop length.** LOOP held + encoder (½ bar, then 1 to 16 bars) or K7. Changing it sets every track to the new
  length. A new pattern is 1 bar: every track 16 steps.
- **Patterns.** 8 slots. BANK A/B turns the pads into slots: current = bright (pulses with the beat while playing),
  stored = dim, empty = off, queued = blinking. Press a slot, or SHIFT + − / +: the switch happens at the end of the
  loop (at once when stopped). An empty slot is a new pattern: 1 bar, track n on channel n, both outputs.
  SAVE (SHIFT + OCT +), then a slot pad: copies the pattern there and continues on the copy.
- **Song.** In the slot bank, LOOP held + a slot pad adds that pattern to the song (the same pad again: one more
  repeat). SHIFT + PLUGIN/DAW plays the song from its first step, pattern after pattern at each loop end. Menu SONG:
  push to clear.
- **Clear.** Menu CLEAR TRACK / CLEAR PATTERN (both undoable).

**Saving.** Patterns and settings save themselves when you STOP, at a pattern switch (the outgoing pattern), and after
a minute without touching the unit; never while recording. So the flash lasts more than ten years of daily playing;
a power cut while playing loses at most the edits since the last stop or the last minute's pause. Writing never stops
the music: flash sectors are only erased in a moment when nothing would sound. If the storage is full the screen says
**STORAGE FULL**: the pattern stays in the looper, the copy in flash is untouched, a switch away does not happen.
Clear tracks or patterns you do not need. A firmware update starts with empty slots (the bootloader erases them).

## 6. Step edit

SHIFT + EDIT. The pads are a page of 8 steps of the active track (pressing one toggles that step and selects it);
− / + turn the page (they pick the track everywhere else), the encoder moves the selection over the whole track (the
page follows it), push toggles the selected step. While the loop plays the page follows the playhead, until you turn
a page or move the selection yourself (entering step edit or starting the loop again makes it follow again). A key
sets the selected step's note (keys held together: a chord). K1-K7: note, velocity, gate, probability, ratchet,
accent, track swing; K8 stays tempo. SHIFT + encoder sets the track's length in steps (1 to 256, polymeter; a new
track is 16), shown on the screen. New steps take the last note played. It is the same pattern as the looper: what you
edit plays at once.

## 7. Arpeggiator

ARP turns it on; keys and pads then feed it, and the ARP screen shows its notes while it plays. LATCH keeps the notes after you let go.
**LATCH with the arp off** works on the keys and chord pads: what you play sounds on after you let go; the next press
with all fingers up replaces it, more presses while something is still held add to it, LATCH off ends it all.
Latched notes follow the settings and the mod wheel as held ones do and are recorded as held: until they stop.
On the MPK mini Plus II a track change (BANK - / +, or encoder push held + a pad) ends what LATCH holds, on the channel
it started on; LATCH stays on and the next chord latches on the new track. Keys still down at the change sound on
until you let go. (On the MPK mini IV, as upstream, latched notes stay on the old track until replaced.) Hold ARP and turn the knobs for
DIVISION, SWING, MODE, OCT, LATCH, SYNC, GATE, BPM (printed above the knobs), or turn the encoder for the mode. The
SHIFT + key labels set division, mode, chord, octaves and swing. Gate, accent and ratchet are also in the menu
(SHIFT + ARP). The looper records the arp's notes.

## 8. Effects

The effects shape everything you hear (live, arp and loop) but the looper records your playing without them, so you
can change them over a recorded loop at any time. Octaver, shadow and drift apply at once to notes already held
(see 4). Music layer: octaver (K4), shadow harmony (K6), voicing (K3). The
octaver and the shadow act on keys, pads, arp and loop alike; the shadow's notes stay in the key and scale shown on
HOME, like the keys and the pad chords.
SHIFT layer: drift, scale shift, spiral echo, strum, trance gate, ratchet, stutter, loop speed (see the knob table).

**Every track has its own effects.** Octaver, shadow, drift, scale shift, echo, strum, trance gate and ratchet belong
to the track: the knobs edit the active track's, and every other track's loop goes on playing with its own (a bass on
track 2 an octave down while the lead on track 4 echoes). They are saved with the pattern; a new pattern starts with no
effects. Patterns saved by 40.06 or earlier give every track the effects those versions had for all tracks.

**Whole notes.** Whatever the effects do, every channel at every output gets note-on, note-off, note-on, note-off: a
note struck again while it sounds (a ratchet, an echo, a layer landing on a pitch already playing, the loop and your
hands on the same note) is ended first and struck again, and its note-off comes only when the last thing holding it
lets go. Synths that count note-ons never hang.

## 9. Mod wheel effects

The mod wheel plays the **active track's own effect** (every track has one: pick GLIDE for the lead and STUTTER for
the drums), on that track only: on what you play live (keys, pads, the arp) and on its loop, while the other tracks
play on untouched. Switch track and the wheel plays the new track's effect, easing in from wherever the wheel is; the
track you left is let go cleanly (its loop back on the beat, its notes ended, pitch and expression back at rest: the
wheel's amount on every other track is 0). All effects are MIDI only (notes, pitch bend, CC 11), so they work with any
synth.

**Picking.** Hold SHIFT and move the wheel: the screen shows the 9 effects as a column in the order of the wheel's
travel (GLIDE at the bottom, STUTTER at the top), the one under the wheel lit and previewed small, playing by itself;
▶ marks the one playing. Each effect has an equal share of the travel, and a border has to be crossed by a couple of
steps before the choice changes, so it never flickers. While SHIFT is held the wheel changes no sound. Let go of SHIFT
and that effect plays at once (its name, number and icon show big for a moment): its amount eases from nothing to
wherever the wheel is in about a tenth of a second, so nothing jumps and nothing waits. SHIFT without moving the wheel
keeps all its other meanings. A new pattern's tracks start on GLIDE; each track's pick is saved with the pattern.

| Effect | How it feels | View |
|---|---|---|
| **GLIDE** | Cinematic varispeed, film-score style: the pitch sinks as you push (GLIDE DEPTH at the top, default 1 semitone), a slow wow swaying on it, deeper the deeper you go, and the loop slows gently with the pitch as tape does. The whole travel is expressive: a touch already sinks it to where the wow is heard, and every equal push from there deepens it by the same felt amount (the same ratio), up to the full depth at the top. The pitch moves like a sprung tape reel: move the wheel slowly and it glides along behind you, throw it and it swoops a little past and settles. It never stops; let go and it glides back to pitch and the loop rejoins the beat | The pitch as a curve easing down from the reference, the wow rippling along it; the loop's waveform stretching |
| **BLOOM** | A harmony layer grows over what you play and over the loop, always in key: low = octave doubling, then the fifth above, then the ninth (added tones that would rub against the chord are left out), at the top soft sparkles an octave or two up on the sixteenths. The layer ends with its notes | A flower opening ring by ring, sparkles at the top |
| **RISE** | Chords, held keys and the arp climb through their inversions, up to 8 steps (each step: the lowest note an octave up); the loop's chords too. A single key climbs an octave a step. In key | A ladder of the steps climbed; each voice lifted off where it was played, the top note named |
| **SHIMMER** | High glitter echoes of every note, in key: an octave up, then also the fifth above, then two octaves up as you push, on the eighths; held notes shimmer again on every beat. Each echo lands on a pitch not already sounding (else an octave higher) and fades from three quarters to half of the note's velocity, so it is heard over the chord | Sparkles rising off the note, more and higher with the wheel |
| **SWELL** | Expression (CC 11): every new attack swells in, from silence to full over a time the wheel sets (nothing at the bottom, a bar at the top), and new notes are struck softer (down to two thirds). Notes within a sixteenth of each other are one attack. Let go of the wheel and expression is back at full | The swell curve over a bar, the expression now as a level |
| **SPREAD** | The voicing opens from close to wide (3 steps: the upper voices fan out by octaves), live and on the loop's chords. A single key stays as it is. In key | Five octaves of keys with the voices lit, a bracket over the span |
| **STRUM** | Chords roll like a harp or a guitar: the wheel sets the time between strings (up to a 1/32 note each), upwards; in the top quarter strokes alternate up and down | Six strings struck one after another every beat, the stroke's direction |
| **DENSITY** | The arp's division doubles (up to twice) and every note gets ratchet repeats (up to 4), each a fresh strike; held notes repeat on the beat, then on every doubled division | 16 steps split into the hits each plays now |
| **STUTTER** | The active track's loop repeats a slice: ¼, then ⅛, 1/16, 1/32 as the wheel rises (off at the bottom); the slice is the one holding the track's last note, so it repeats what you just heard. Held notes are struck again every slice and the arp restarts its pattern every slice | The bar as a ring, the slice repeating lit |

**BEND RANGE** (menu GLOBAL, default 2 semitones) must match the pitch-bend range of your synths: GLIDE sends its depth
as a share of it. **GLIDE DEPTH** (menu GLOBAL, 1 semitone up to the bend range) is how far GLIDE sinks at the top.

Every effect acts on what is sounding while the wheel moves, not just on the next note (SWELL and STRUM shape each
new attack). RISE and SPREAD re-voice held chord pads, held keys (all keys held together count as one chord) and the
arp at once; only the notes that change pitch move. The looper records your playing, never the effect.

**Pitch wheel.** Pitch bend on the active track, its whole range both ways whatever the mod wheel does: each channel
sends one bend, the pitch wheel plus the effect's (GLIDE) plus the loop's recorded bend automation, added up.

## 10. Tempo and sync

- K8, TAP TEMPO, or ARP + K8 set the internal tempo (40-300 BPM).
- **Clock** (menu CLOCK, or SHIFT + SYNC key): **INTERNAL** (default): the unit is the clock. **FOLLOW**: an incoming
  USB MIDI clock takes over; Start, Continue, Stop and Song Position move the loop with it. While FOLLOW is set and no
  clock comes (none for half a second), the unit plays on its own tempo and says so (WAIT, below).
- **Clock out** (menu CLOCK OUT: off, USB, DIN, both; default BOTH): the clock and Start/Stop/Continue go out. The
  first clock goes out with Start, on the loop's first beat (with the first metronome click and the first arp step),
  so gear that follows starts exactly with the loop. With FOLLOW set the clock goes to DIN only, never back to USB:
  the unit passes a DAW's clock on to DIN gear.
- **Metronome** (SHIFT + TAP): a wood-block click on the beat (louder on the bar) on the CLICK CHANNEL (default 10),
  to USB and DIN, while playing.
- **On screen**, top line, left of the beat dots: **INT** (own clock), **EXT** (following a clock), **WAIT** (FOLLOW
  set, no clock coming); a **>** after it while clock goes out. The tempo shown is the tempo set; while following it
  is the incoming tempo, measured over two beats, and it changes only when the incoming tempo really changes (a DAW
  at 99.5 BPM shows one steady number). The STOP/PLAY LED flashes in the same instant the beat's clock goes out.
- **Timing.** The clock runs on the unit's 50 kHz timer, whatever the screen or the flash is doing: on DIN every
  clock byte goes out on time (a byte already on the wire can delay it by at most 0.32 ms); on USB it is handed to the
  port within a fraction of a millisecond and the computer picks it up on its next 1 ms frame. The notes of a beat
  (click, loop, arp) follow right behind its clock. Saving to flash waits for a gap in the clock long enough for a
  flash erase (16 ms), so it never delays a tick or a note; with USB clock out at fast tempos (above about 120 BPM
  while playing, 130 BPM stopped) there is no such gap and saving waits. Only if the flash runs out of erased space
  while the transport is stopped does a save go anyway: DIN stays exact, the stopped USB clock may have one late
  tick. To check the clock: `python3 tools/mpk4_clock.py` (tempo, jitter, worst gap, click offset).

**Ableton Live, the MPK as the clock (master)**
1. MPK: menu CLOCK = INTERNAL, CLOCK OUT = USB or BOTH (the defaults). Set the tempo on the MPK.
2. Live: Settings, Link/Tempo/MIDI. Under MIDI Ports, the input "MPK mini IV ... MIDI Port": turn **Sync** on.
3. Live's control bar now shows **EXT** left of the tempo: click it. Live follows the MPK's tempo, and PLAY / STOP on
   the MPK start and stop Live. If Live sounds a little late against the MPK, set that input's **Sync Delay** (shown
   when the port's Sync is on) until the clicks line up.

**Ableton Live as the clock, the MPK following**
1. Live: Settings, Link/Tempo/MIDI. Under MIDI Ports, the output "MPK mini IV ... MIDI Port": turn **Sync** on (leave
   Sync off on the MPK's input, so Live does not also follow the MPK).
2. MPK: menu CLOCK = FOLLOW. The top line shows WAIT until Live sends clock, then EXT.
3. Press play in Live: the MPK starts with it; Live's tempo shows on the MPK. CLOCK OUT DIN or BOTH passes the clock on
   to DIN gear.

**A DIN device as the follower (e.g. Squarp Hermod+)**
1. Cable: MPK MIDI OUT to the device's MIDI IN (for the Hermod+, its MIDI input with the TRS adapter it came with).
2. MPK: CLOCK OUT = DIN or BOTH.
3. Device: set its clock / sync source to that MIDI input (Hermod+: in its settings, clock in from the MIDI input the
   cable is on), so it follows tempo and Start / Stop.
4. Press PLAY on the MPK: the device starts on the MPK's first beat. With the MPK following Ableton (above), the
   device follows Ableton through the MPK.

## 11. Menu

One menu with three tabs along the bottom: **TRACKS · ARP · GLOBAL**. PROG EDIT (SHIFT + OCT −) opens it at TRACKS,
CONFIG (SHIFT + ARP) at ARP, CONFIG (SHIFT + NOTE REPEAT) at ARP's repeat rate, GLOBAL (SHIFT + LOOP) at GLOBAL; any
of them again, or LOOP, closes it. − / + walk the tabs (round). Turn the encoder to pick a row, push to change it
(turn), push again to finish; an action row runs on push. The mod wheel's effect is picked with SHIFT + the wheel
(see 9). Every setting changed here is heard at once on what you hold (see 4).

| Tab | Rows |
|---|---|
| TRACKS | TRACK CHANNEL / OUTPUT / MUTE / SOLO / LENGTH / SWING (the active track), QUANTIZE (record grid), CLEAR TRACK, CLEAR PATTERN (push, undoable), SONG (steps in the song; push clears it) |
| ARP | ARP GATE, ARP ACCENT, ARP RATCHET, REPEAT RATE (note repeat division) |
| GLOBAL | THEME (EMBER, OP NEON, LCD OLIVE, AMBER, PAPER, DMG, PHOSPHOR), KEY MAP, SCALE CHORDS, PAD OCTAVE (see 4), CLOCK, CLOCK OUT, CLICK CHANNEL (see 10), BEND RANGE (1-24 semitones), GLIDE DEPTH (1 semitone to the bend range; see 9), HARDWARE TEST (push: the hardware readout; turn: page, push: back, SHIFT + push: LED test) |

## 12. LEDs

| LED | Shows |
|---|---|
| STOP/PLAY | Flashes on the beat while playing (switched with the beat's clock byte) |
| REC / OVERDUB | REC lit while recording, blinking while armed (stopped); OVERDUB blinking while waiting for the next bar, slowly while recording automation |
| SHIFT, LOOP | Held; LOOP also while the menu is open, dim while the song plays |
| ARP, LATCH, NOTE REPEAT | On; LATCH dim when only FULL LEVEL is on |
| TAP TEMPO | The beat (brighter with the metronome on) |
| OCT − / + | The keys' octave (brighter the further) |
| BANK A/B | First colour: chord pads; second colour: pattern slots |
| PLUGIN/DAW | First colour: CC knobs; second colour: song playing |
| UNDO | Something to undo |
| − / + | Blinking while a pattern is queued |
| Pads | Chord function in the theme's colour and its two turns of hue (home, away, tension); slots, steps or tracks as above. At power-up: the boot animation's sweep, column by column |

## 13. Updating and recovery

Once: `python3 tools/fetch_stock.py` puts Akai's stock image on the computer (OPEN MPK4 images are assembled from
it). Then flash with `python3 tools/mpk4_flash.py flash firmware/build/openmpk4_app_package.bin --write` (or a release's
app package, or the full `firmware/build/openmpk4.bin`); it enters update mode by itself. Without `--write` it is a dry
run that only checks the image. If anything goes wrong: unplug, hold **SHIFT + UNDO**, plug in: the screen shows
"Upgrade" and the flasher works. Back to Akai's firmware: `python3 tools/mpk4_flash.py flash stock --write`. A crash restarts the unit in
update mode; a hang restarts the firmware (watchdog).

## 14. Decisions beyond the plan

Choices this firmware makes beyond its original plan:

- REC always adds to the active track (40.02 replaced it); OVERDUB punches in at the next bar; SHIFT + REC clears the
  track instead of setting the quantize grid (that is in the menu); PLAY while armed starts recording at once.
- Patterns, settings and MIDI: saves at STOP, at a switch and after a minute untouched. Pitch bend, CC and pressure
  are coalesced to their latest value per channel and controller whenever an output (USB or DIN) is behind, so a wheel
  never crowds out notes.
- Encoder push toggles HOME / TRACKS; on TRACKS the pads mute tracks (SHIFT: solo).
- SHIFT + pads 2-4 choose what the pads send (program change, CC 16-23, notes 36-43); 5-8 choose what the encoder
  edits on HOME (style, scale chords, scale, key map).
- PLUGIN/DAW: knobs as CC 24-31 on the active track (the stock knob numbers), recordable as automation. SHIFT
  (USER PRESETS): song on/off.
- SHIFT + OCT − (PROG EDIT): the menu at its TRACKS tab (the track setup, the nearest thing to a program). SHIFT +
  OCT + (SAVE): copy the pattern to a slot. The pads' octave moved to the menu.
- SHIFT + ARP and SHIFT + NOTE REPEAT (both CONFIG): the menu's ARP tab.
- SHIFT + the mod wheel picks its effect (9 zones); SHIFT pressed and released without moving the wheel does what it
  did before. A pick plays at once, its amount easing in over 120 ms from where the wheel is (40.06's soft takeover,
  resting until the wheel came back down, is gone).
- The SYNC labels (key 25, ARP + K6) switch clock follow.
- LOOP held + slot pad builds the song; the menu clears it.
- Effects and the wheel's effect are per track, saved in the pattern (its track records grew from 6 to 12 bytes);
  a 40.06 pattern gives every track the global effects that version saved. Key, scale and style stay shared.
- The mod wheel's effects play on the active track only; GLIDE and STUTTER move that track's loop on its own playhead
  (the others stay on the beat) and it rejoins the beat when the effect comes back to rest. GLIDE's depth curve: rest
  at 0; over the first 8 of 127 steps it fades in to the depth whose wow (an eighth of the depth) is 6 cents, the
  smallest a slow wow is heard at; from there to the top each step multiplies the depth by the same ratio. With the
  defaults (1 semitone, bend range 2): 46 cents at the onset, 53 at a fifth of the travel, 68 at half, 86 at four
  fifths, 100 at the top (40.06: linear, 20 / 50 / 80 / 100, its wow under 6 cents for the lower half). The pitch
  follows as a spring (natural period 1.2 s, 60 % damping: 63 % of a throw in about 0.3 s, a ~9 % swoop past it). Its
  bend goes out at most every 5 ms in steps of at least 16 (a few cents), so DIN keeps up.
- The mod wheel sends no CC 1: the effect decides what it sends (SWELL: CC 11, expression).
- SWELL swells each attack in rather than mapping the wheel straight to CC 11: at rest the synth keeps its own
  expression, and picking SWELL with the wheel low never silences a track.
- Held notes follow every setting live (see 4). Keys held together form one chord for RISE / SPREAD. Choosing another
  pad mode (notes, CC, program) still ends the pads held. A note-off is never lost when an output is full (DIN at
  31250 baud, a stalled USB host): it waits for room, and never overtakes the note it ends (a note timed for a
  clock tick queues behind what DIN still has to send); a note-on that finds no room is dropped instead, and then so
  is its note-off.
- One rule for every note leaving the unit, per output, channel and note (firmware/src/midi.h): a note-on of a note
  sounding is a re-strike (its note-off goes first), only the last of the things holding a note sends its note-off,
  and a note-off of a silent note is never sent. The effects keep to it themselves (a pitch struck twice in the same
  millisecond is one attack; a note re-voiced by a setting change carries on rather than being struck again); the rule
  is the guarantee, and STATUS counts every time it had to act.
- The debug stream (tools/mpk4_inputs.py, every line stamped with milliseconds) reports each second the active track,
  its wheel effect and amount, and the note-rule count, and a WHEELFX line whenever the wheel's effect changes;
  tools/mpk4_notecheck.py reads such a log and says which effect any doubled or orphan note came from.
- Metronome on channel 10 (menu), wood block 76 on the bar, 77 on the beats.
- The press that skips the boot animation is consumed rather than played: a press made to wake the unit should not
  sound. Knob turns, the wheels and the pedal are not presses and work during it.
