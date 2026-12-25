# Sound, recording and export

Use **M** to balance the strips, **F** to work with effects, **B** for bus controls and metering, **R** to record and **E** to analyze and export. All use stereo at 48 kHz. On a focused control, **U** opens its [automation lane](WORKFLOW.md) and **l** learns a continuous MIDI controller where available.

## Follow the signal

| Path | Processing order |
| --- | --- |
| Track 1–8 | Instrument + audio clips → trim, polarity, stereo and ducking → EQ → three inserts → fader and pan → group or master |
| Group 1–4 | Sum of assigned tracks → trim, polarity, stereo and ducking → EQ → three inserts → fader and pan → master |
| Send A / B | Track or group signal after inserts or after fader and pan → delay / reverb return |
| Return | Fixed effect → remaining inserts → EQ → trim, polarity, stereo and ducking → fader and pan → master |
| Master | Sum of direct tracks, groups and returns → trim, polarity, stereo and ducking → EQ → three inserts → fader → linked lookahead limiter → output meters |

A muted or soloed-out track also stops feeding its sends. An existing effect tail can still decay. Delay can feed reverb using the delay return's own post-fader Send B. Returns stay audible during track solos unless muted. The sidechain key for ducking comes directly from an instrument and its clips, before track processing, even when that strip is muted.

### Balance, EQ and effects

- In **M**, choose a strip with Left and Right and adjust its fader with Up and Down. In the compact vertical layout use Up and Down to select and Left and Right for level. Shift makes coarse adjustments. **[** and **]** pan. Press **m** to mute or **s** to solo a track or group.
- Press **Tab** for EQ. Up and Down choose the high-pass, low shelf, two bells, high shelf or low-pass. Enter cycles enable, frequency, gain or slope and Q where available. Left and Right change the value. **b** compares with EQ bypassed.
- In **F**, pick a slot. **a** opens the effect picker. Choose compressor, drive, chorus, delay, reverb, dynamic EQ, three-band compression or transient shaping. Enter edits an occupied slot. **Tab** returns to the chain. **b** bypasses, **[** and **]** reorder, and **x** removes a replaceable insert. Slot one on each return holds its own fixed effect. Use **g** and **G** to visit the group and return racks, **0** for the master and **1–8** for individual tracks.
- In the chain, select Send A or B and use Left and Right to set how much goes to each effect. Both start down. Use the pre-fader switch if you want to lower the dry fader while keeping the sends up.

Changing an insert's position moves its settings, assigned modulation, controller mappings and automation together, including pattern overrides and stored mix settings. Replacing an instrument or effect clears controller mappings to the outgoing device and bypasses its song and pattern automation. This keeps all original points available in **U**. Revisit the target before re-enabling a curve. Even identical names such as `fx1.on` can address a different processor after replacement.

### Find an effect setting

Select a loaded processor or a return in **F** and press **h**. Try **Ease harshness** on dynamic EQ, **Bus balance** on three-band compression or **Round attacks** on the transient shaper. Pick a starting point by its description and adjust to the actual signal. A threshold that works for one recording may do very little on another.

| Keys | Action |
| --- | --- |
| **↑ ↓**, **Home**, **End**, **/**, **x** | Select a preset, jump to the first or last, search descriptions and names, or clear search |
| **F5**, **F7**, **F8** | Play, loop the pattern or stop |
| **Space**, **a**, **b** | Compare, return to the current settings or hear the selected preset. Move through presets while B is active. |
| **← →**, **Shift**, **\*** | Blend by 5%, blend by 20% or reset to 100%. Drag the bar for a precise amount. Choices switch halfway. |
| **j k**, **Page Up**, **Page Down** | Scroll through the changes. A lilac ∿ marks a control with automation. |
| **Enter**, **Esc** | Apply the displayed settings as one undo step, or return to the rack without applying |
| **n**, **Tab** | Save the current A settings, or jump between factory and personal presets. You can also use **n** directly on a slot in the rack. |

The browser keeps sidechain routing, bypass, modulation, controller mappings and existing automation. Live automation still overrides the base values. A bypassed effect stays bypassed. To hear it, exit the browser and use **b** on the slot. Return slot 1 stays wet only. Its saved preset uses the effect's default Mix when loaded on an ordinary insert. Comparing affects playback, including any new recording of the processed signal. A project save during comparison preserves A until you apply B.

Personal presets live in `presets/effects/EFFECT/NAME.json` under the Studio home. Use a new name each time. Files are never overwritten. All eight processors include a Default entry to restore their factory controls. Applying a preset copies the settings into the project, so it travels without the preset file.

### Control dynamics by frequency and attack

Open a filled slot with Enter, use the arrow keys to choose and adjust a control and **/** for a precise value. Use Page Up, Page Down, Home and End in longer lists. A moving bar shows the detector level and signed gain change in dB. Press **t** to hear exactly what the processor is responding to. Press it again to hear the difference from the dry signal, or **Esc** to return to the mix. **3-BAND** cycles through its three output bands before the difference. The listening signal has 6 dB of attenuation and a guard on peaks. It goes only to the monitor. Recording, downstream effects and export keep the actual processed audio. Changing to another slot, bypassing or leaving **F** ends the audition.

| Processor | First adjustments |
| --- | --- |
| **DYN EQ** | Pick Bell, Low shelf or Hi shelf. Sweep Frequency and Q while listening to the detector. Set Threshold so troublesome peaks cross it. Negative Range cuts at most that many dB, positive Range adds emphasis on peaks. Static gain always applies. With Wide the filtered detector drives gain on the whole signal. |
| **3-BAND** | Choose the two split frequencies. Listen through Low, Mid and High. Set each threshold and ratio independently. Ratio 1 leaves that band uncompressed. Max cut caps the reduction. Gain trims individual bands. Mix blends with an uncompressed, phase-matched sum. |
| **SHAPER** | Attack controls the leading edge and Sustain controls the body. Both use signed dB. Focus adjusts the time used to distinguish a new hit. Recovery changes how quickly the detector resets. Set Floor to keep background noise from triggering it and Key low / high to narrow the detector bandwidth. |

All three can use **Self** or any track as a sidechain, including a muted strip. A track key uses the instrument and its clips before processing. **DYN EQ** and **SHAPER** can apply gain to stereo, mid, side, left or right. With Self the detector follows that choice. An external track supplies a linked stereo key. **DYN EQ** and **3-BAND** offer peak and RMS detection, soft knee, attack and release controls. The three-band crossover uses fourth-order Linkwitz–Riley filters. Even with zero gain changes the phase differs from a bypassed strip. Use its own Mix control for parallel compression.

After **E → a** finishes, press **d**. Each line shows the largest cut and lift, the fraction of time with at least 0.1 dB of gain change, and where the largest change occurred. Use Up or Down, then **Enter** to jump to the affected row, **F** to inspect that insert or **B** to open the strip. The report samples the controls once per 64 audio frames, before makeup, output trim and wet/dry blend. It also includes the original compressor and strip ducking. Use **Tab** for the final limiter and output peaks.

### Listen and adjust EQ with the spectrum

From **M** or **B**, select a strip and press **z**. The signal trace uses the left scale in dBFS. The purple EQ response uses the right scale in dB. The highlighted diamond is the selected band. Open circles are disabled. When an effective EQ target differs from the stored response, an orange dotted curve shows it. This makes it possible to see what automation is doing while editing the underlying control.

| Keys | Action |
| --- | --- |
| **1–8**, **0**, **Tab**, **Shift+Tab** | Inspect a track, master, next or previous strip, including the two returns and all groups |
| **t** | Switch between Output, Pre EQ and Post EQ. Pre and post follow the actual insert order above. Output includes the fader and mute, or the limiter on the master. |
| **c** | Show stereo, mid, side, left or right. This changes only the display. |
| **f** | Freeze the current frame or resume. A strip or tap change also resumes. |
| **n**, **x** | Pin one frame as a green reference across strip and tap changes, or clear it |
| **h**, **r** | Show held peaks, or reset the trace, peaks and frequency probe |
| **[ ]**, **e**, **b** | Choose a band, switch the band on/off or bypass the strip EQ |
| **← →**, **↑ ↓**, **− =** | Move frequency, gain or high-pass slope, and Q where available. Shift gives larger changes. |
| **.**, **Enter**, **d** | Cycle the focused field, set an exact value or restore that field's default. **U** opens automation and **l** learns a controller for that field. |
| **o** | Set the selected band's frequency to the probe, or to the strongest peak if no probe is placed. The frequency stays within the filter's range. |
| **Space**, **z**, **Esc** | Play or stop, close the graph or go back |

Click empty space on the graph to inspect a frequency. Drag there to sweep the probe without changing the EQ. Drag a band handle to adjust frequency and gain together. One undo restores both axes. The monitor, recorded take and mix stay unaltered by opening, freezing or pinning the graph. A muted track is still measurable at its EQ.

The display uses 8,192 samples at 48 kHz, about 171 ms, with a Hann window. Narrow stationary components are calibrated to peak amplitude. Stereo uses mean left/right power. Mid and side use half the sum and half the difference. The strongest local maximum uses interpolation between bins. The line falls gradually after transients. A slow screen can miss short events. Gaps reset the live window. Use the export report for energy across the complete selection.

### Route tracks to a group

Groups let you process several tracks together. You can ride the level of the whole section with one fader and keep its internal balance.

1. From **M**, press **o** for Routing. Each row is a track. The filled circle shows its saved output. A diamond shows a different live destination when controller preview or automation changes the route.
2. Choose a track with Up and Down or **1–8**. For a batch, press **x** on each track to mark it. **\*** selects all or clears the marks. Choose the destination last, using Left and Right. **0** chooses a direct path to Master. **n** names a group. The four meters below the grid show membership, level and peak.
3. Press Enter to apply the chosen output to the marked tracks or the current track. A single click positions the cursor. A double-click applies. Undo restores the batch in one step. While the grid is open **m** and **s** control the current track. **l** maps its output to a controller. **U** opens output automation. **Space** plays the arrangement.
4. Press **g** to jump to the destination fader, or **o** to leave at the current track. Outside Routing, **g** switches between the track and group banks. Delay, reverb and master stay in both banks. **M**, **F** and **B** carry the selected strip between them. **1–8** return to tracks, **0** to the master.
5. In **F**, **g** and **Shift+G** step through the track rack, four group racks and the two expanded return chains. Use this last page for inserts after the fixed effects and to send delay into reverb. In **B**, the track's Output field also sets its destination.

A track feeds one destination. Switching uses a 64-frame crossfade. Groups have two sends each and feed the master directly. A track send skips its group processing. To send the processed section as a whole, turn up its group send and check the individual track sends.

Soloing a group opens all its members. Soloing one track keeps its parent open. Multiple solos combine and explicit mutes win. Muting a group also closes its members' sends, even pre-fader sends. You can still see and export each member's own strip signal. Muting a return is independent.

### Save and compare mixes

1. On **M** or **B**, press **V**. Press **n** to store the current balance. Give it a name or press Enter for the next free name. Studio keeps up to 16 versions in the project. **Ctrl+S** saves them to disk.
2. Press **Esc** to work on the mixer or bus. When you want to compare a change, return with **V**. Use Up and Down to select a version. A double-click selects and auditions it.
3. Press **F7** to loop the current pattern or **F5** to hear the song. **Space** switches between **A** (current) and **B** (preview). Lowercase **a** and **b** select either side directly. The transport continues. Watch the momentary loudness reading when comparing balances.
4. Left and Right set the blend in 5% steps, or 20% with Shift. You can also click and drag the blend bar. Faders and frequency controls follow their usual knob travel. Switches and choices change at 50%. The list shows current values and the result at this blend. **j k** or Page Up and Page Down scroll a long list.
5. Press **1–8** for a track, **0** for the master or **Tab** to include the groups and returns in the selection cycle. **[ ]** cycle through levels, sends, EQ, stereo, dynamics and insert settings. **\*** restores all strips, all controls and 100% blend.
6. **Enter** applies the selected blend in one undo step, even if you're listening to A. **Esc** or a screen change ends the preview. **r** renames a version. **u** replaces a version with the current live desk. **x** removes one. Replace and remove ask for `YES`.

Each version stores the routed mixer and insert controls, including mute, solo, sends, sidechains and limiter. Levels covers fader, pan, input trim, mute and solo. Sends covers both effects sends, pre/post and the track destination. Stereo covers width, mono bass, crossover and polarity. Dynamics covers ducking and the master limiter. Compressors, including master glue, belong to Inserts.

The project keeps its own instruments, controller mappings, modulation and automation. **∿** marks a value with an enabled automation lane. That lane takes precedence where it is active, including during comparison. Controller moves still edit A. Saving during preview saves A. A mixed recording captures the balance you hear, before monitor controls. To keep an exact reference, store A before touching the controller.

If a slot contains a different effect, the comparison lists it and keeps the installed effect playing. Pick a narrower scope, use **!** to apply only compatible settings, or restore the matching effect before pressing Enter. Saved mixes hold control values. They share the current order of processing and running effect tails.

### Shape a bus

**B** starts at the master when opened in a new session. Entering from **M** or **F** follows the selected channel. **1–8** choose a track, **0** goes to the master, and **Tab** or Shift+Tab steps through tracks, master, both effects returns and groups. Up and Down choose a field, Left and Right change it. Use Enter for an exact value or to flip a switch. **d** restores the control's default.

- Set **Input trim** before adjusting dynamics. On a return it follows the effect and EQ. **Invert polarity** flips both channels together.
- **Width** changes the side signal. At 0% you hear the mono sum and at 100% you hear the source width. **Mono bass** attenuates low-frequency side information below **Bass split**. Try listening in mono if the correlation often goes negative.
- On the strip to turn down, set **Sidechain** to the track that should make room for itself. Watch **Duck** as you adjust the threshold and maximum reduction. Attack and release control how rapidly the gain changes. Select **off** to disengage.
- **g** switches the first master compressor in and out. If it has been removed, add a compressor on the master in **F**. Its controls also appear in **B** on the master. **Glue** shows total indicated gain reduction across master compressors.
- **Limit ceiling** sets the output sample limit between −12 and −0.3 dBFS. **Limit recovery** controls the return to unity gain. The limiter uses 48 frames of lookahead. A low ceiling can produce substantial gain reduction. Check **Lim**, turn down the input or fader and compare the result.

### Check the monitor signal

In **B**, press **a** to cycle Stereo, Mono sum, Side, Left and Right. The mono sum is the average of both channels. Side sends half their difference to both ears. Left and Right send a single channel to both ears. **i** lowers your listening level by 18 dB. Changes ramp over 5 ms. **x** restores stereo and normal level. Leaving **B** also restores stereo and **removes dim**, so set a comfortable hardware level first.

These checks affect only the live output. The master recorder, meters, project and file exports stay in stereo at the original level.

### Compare with a local reference

1. Press **B** then **j**. Press **o** to open a local WAV, AIFF or FLAC. Tab completes a path. A relative path starts in the project folder. Another way in is **Ctrl+B**, highlight a single file and press **Shift+J**.
2. Press **c** to start the mix at the tracker cursor or **g** to enter an absolute song row. **[ ]** shift the mix start a bar. **+ −** change the length from one to sixteen bars. The maximum window is 30 seconds, rounded down to whole rows. It ends earlier at the song boundary.
3. Use **← →** to move the file start a second at a time, with Shift for ten seconds. **e** accepts a decimal number of seconds. If you reach the end of the file, Studio shortens both sides to the available audio.
4. Press **Enter** for a fresh measurement. This includes the current unsaved song, channel settings and master processing. It uses a separate renderer and leaves the transport alone. It takes a snapshot, so use **Enter** again after changes.
5. Press **a** for your mix, **b** for the file or **Space** to start and switch. Switching keeps the playhead in place and fades over 5 ms. **r** restarts the loop. **F8** stops playback or cancels pending work. Before listening, finish recording and turn off **F10** external sync. Audition stops the song. **m** cycles the monitor modes described above. **i** dims, **x** resets, and **Esc** returns to Bus.

**h** switches loudness matching. Where both sides have measurable integrated loudness, matching reduces only the louder one by the difference in LU. Silence and excerpts shorter than 400 ms can leave matching unavailable. Studio also lowers **both** monitor signals equally if either estimated true peak would exceed −1 dBTP. Check the indicated common monitor trim. This keeps the comparison ratio when switching matching off. Your mix, exports, takes and the reference file are unchanged. No file path or audio is saved with the song.

The Levels view shows the unadjusted readings, with a momentary loudness graph when space permits. Peak time is relative to each excerpt. **Tab** opens the 13-band table, using the current matching setting. **t** switches stereo, mid, side, left and right. Use **↑ ↓** for more bands. Positive differences mean more energy in your mix. The center graph spans ±12 dB and the readout continues past either edge. A dash marks an unavailable value or a ratio involving a band at or below −120 dBFS. Match comparable sections by ear before deciding whether to adjust EQ.

### Read the meters

The right side of **B** always measures the master output except for the selected strip's Duck indicator. Press **r** to start a fresh measurement. Any sound reaching the output, including an audition, contributes. For a repeatable assessment of the arrangement, use **a** in **E**.

| Reading | Interpretation |
| --- | --- |
| L / R | Stereo output levels in dBFS |
| Peak | Largest individual sample since reset |
| ~ dBTP | Estimated peak including samples interpolated between output samples |
| M / S | Momentary loudness over 400 ms and short-term loudness over three seconds |
| I | Integrated programme loudness with quiet windows gated out |
| Max M / S | Highest momentary and short-term loudness readings since reset |
| LRA | Estimated loudness range, in LU. Requires enough short-term readings above the gate |
| PLR | Estimated true peak in dBTP minus integrated loudness in LUFS. Larger values mean more space between average loudness and the largest peaks |
| Corr | Short-term left/right correlation from −1 through +1. Negative values can indicate cancellation in mono |

Press **h** on the bus screen to see loudness history. **+** and **−** zoom from 15 to 120 seconds. The two curves show momentary and short-term readings, with integrated loudness as a horizontal reference. The history includes times spent on other screens. Press **r** to clear it and reset the measurements.

The range estimate follows [EBU Tech 3342](https://tech.ebu.ch/docs/tech/tech3342.pdf). Studio samples three-second windows ten times per second, uses absolute and relative gates, and estimates the spread from the 10th to the 95th percentile in 0.05 LU bins. The offline range calculation includes half a window of zero padding at the end. This affects neither the exported length nor the integrated measurement. Treat very short programme ranges with caution.

The loudness meter uses the 48 kHz stereo K-weighting and overlapping 400 ms blocks described by [ITU-R BS.1770-5](https://www.itu.int/dms_pubrec/itu-r/rec/bs/R-REC-BS.1770-5-202311-I%21%21PDF-E.pdf). Studio estimates the relative gate with 0.1 LU bins. The peak estimate uses a four-times grid with windowed sinc interpolation. These are production aids. The limiter constrains sample peaks and a reconstructed waveform can exceed that ceiling. Verify a final master with the delivery service's required meter when compliance matters.

## Record

1. Save the project under a name. Set the tracker cursor first if you want to place a clip there. Open **R**. Choose options with Up and Down, then Left and Right. In a narrow terminal **Tab** switches panes.
2. Pick **PipeWire input** for a stereo hardware or software source. The input stream opens on arm. Check the connection in your PipeWire patchbay. Input monitoring is off. Alternatively choose **Master** for the processed mix or **Tracks** to bounce one or more strips internally.
3. For **Tracks**, toggle each desired strip with Enter. **Pre** takes the raw synth and clips. **Post** includes processing, fader and pan even when muted or soloed out. These taps omit the shared returns. The master tap includes the limiter with its delay compensated. File browser previews wait during a master take.
4. Choose 1, 2, 4, 8 or 16 bars or record until stopped, up to three minutes in the latter mode. **Now** begins on arm. **Next bar** waits for a downbeat from the tracker or MIDI clock. Press **r** to arm, then **F5** to start a stopped song or send external transport and clock.
5. Press **r** again to disarm or finish. A synced take stops on a bar boundary. **Esc** cancels. If the clock stops, Studio keeps only complete bars. A partial first bar is discarded. It uses the tracker's actual bar times or fits the incoming MIDI ticks to smooth clock jitter.
6. The resulting WAV and a JSON description live in the project's `recordings` directory. Check the message and `input_gap_frames` on input takes. A nonzero value means the capture lost or missed frames. Check routing and system load before recording again.

The **Library** destination keeps the take available in the sample browser. **Sampler** sends it to the selected instrument. **Drum** lets you review slices, select with Up and Down, nudge with Left and Right, add with **a**, remove with **x** and listen with Space. Enter writes the slices to pads. Esc keeps the take alone. **Tracker clip** places a Once clip from the saved cursor to the pattern boundary. **Song clip** uses the absolute song position captured at arm time. It continues over pattern changes, up to the end of the source or song. These placements use the cursor even if recording begins on a later downbeat. Press **G** in Clips to switch scopes. Use **D** for [waveform editing, looping and independent pitch and time changes](WORKFLOW.md#audio-clips). Save the project to retain assignments.

## Punch in a song recording

Use **R** then **Shift+P** to capture a precise range of the arrangement. Or drag along a track in [Song View](WORKFLOW.md#song-view) and press **P**. This is useful for replacing a phrase, recording a live instrument or printing a run through several sections. Use the internal transport. If Studio follows external clock, switch it off with **F10** first.

1. In **R** choose **Master**, **Tracks** or **PipeWire input**. The punch panel uses this source, including the track mask and pre/post tap. It keeps the source strips unmuted and has its own range and placement settings.
2. **Shift+P** opens the range at the tracker cursor. If a ranged cue starts there, Studio picks it up. **[** and **]** cycle through saved ranges. A track-specific cue also selects its destination. Choose a different destination with **1–8**.
3. Set the start row, exclusive end row and zero to eight bars of lead-in. **Enter** accepts exact values. Shift with Left or Right moves by a beat. **Home** and **End** extend to the song edges. Drag the arrangement ruler for a rough selection. Lead-in plays the actual preceding rows and stops at the song start.
4. **Layer** adds another song clip. **Replace** clears just the overlapping part of song clips on the destination. Existing pattern clips and tracker notes keep playing. Use **Space** to rehearse what you will hear. The source can include the destination's existing audio in Layer mode. For a clean bounce choose an empty destination.
5. Press **r** to play from the lead-in and capture just the selected window. The result opens in **D**. Check the waveform, press **a** to audition and **Ctrl+S** to save. **Ctrl+Z** restores the previous placement. The source WAV remains available for reuse.

Press **Esc** to discard the take while recording. **r** or **F8** stops early and keeps a usable partial take in the project recordings folder. An early stop, a capture gap, a full disk queue or a changed arrangement leaves the previous placement intact. A missing audio connection can supply silence. Check the input before performing. A disk error can prevent the file from being saved.

The punch window can be 10 ms to 15 minutes. Stereo float WAV uses about 23 MB per minute. Studio streams the capture to a private file with about 5.46 seconds of buffering. The final sample loads into RAM for editing and playback. A full 15-minute stereo take needs about 346 MB in each of disk and sample memory. Budget separately for additional recordings. Independent time stretching is limited to five minutes per operation. You can split a longer clip first.

## Loop recording and comping

A comp combines parts of several takes into one performance. Start at the tracker cursor, open **R** and press **t**. A single recording can hold 1–16 passes and up to three minutes of recorded audio. Rehearsal time is extra. Use internal transport for exact, equal-length loops. **F10** changes clock mode. Ordinary next-bar recording still accepts incoming MIDI clock.

1. Choose **Master**, **Track sum** or **PipeWire input**. For a track sum, move to Inputs and toggle source tracks with **1–8**. Pre and Post work as above. With an external controller, play your instrument on a source track. Select a separate destination if you want to keep the performance and the instrument independent.
2. Set the first row and exclusive end in this occurrence. **0** selects the whole pattern. Choose the number of passes, up to two unrecorded rehearsal loops and the destination. **Space** repeats the range for practice. Confirm how many repeats share this pattern. Use **u** for an independent copy of this occurrence.
3. **r** starts playback and recording in one action. Recording stops automatically. **r** again finishes at the end of the current pass, or cancels during rehearsal. **F8** keeps only completed passes. **Esc** discards the capture. Song edits made during the take use the new grid on the next start. Instrument and mixer moves are live.
4. Studio saves a stereo float WAV and its timing information in `recordings/`, then opens the comp editor. The project itself has no new clips yet. Reopen previous sets from **R t b** and press Enter. **Tab** from Setup returns to the most recent edit in this session. A recording may contain silence. Check the recorded waveforms and input gap messages before moving on.

### Choose the best parts

The top strip shows the chosen pass for each destination row. Each row of waveforms below it is a full pass. New sets start with the last pass selected throughout.

| Keys | Action |
| --- | --- |
| Up / Down, Left / Right | Select a pass and move across time. Home and End go to either edge. Page Up and Page Down move a beat. |
| **Space**, **c**, **F8** | Hear one pass, hear the comp or stop. A marked range limits the preview. The destination strip's effects, fader and mutes apply. |
| **o**, **h** | Toggle looping or backing tracks. Backing excludes existing material on the destination strip while previewing the choice. |
| **z**, Shift+Left / Right | Mark a range, or extend it directly. Drag over a waveform to mark with the mouse. Esc clears a mark. |
| Enter, **a**, Delete | Keep the highlighted pass over the selection, use it throughout, or leave a gap. A double-click keeps one cell. |
| **−**, **+**, **d** | Undo and redo these choices, or recall the recognized comp already placed at the destination. |
| **[ ]**, **f** | Adjust crossfade time by 1 ms or enter 0–100 ms. Adjacent cuts overlap with complementary linear fades. Studio shortens fades on very small rows. |
| **1–8**, **j**, **u** | Change target track, pick a destination row, or isolate this repeat before placement. |
| **K** | Place, or update a recognized prior comp. This is a single project edit. Save it with Ctrl+S. |
| **Shift+X** twice | Replace existing audio in the window when it would block placement. This also clears audio in any gaps you chose. The portions outside the window, MIDI notes and original audio files remain intact. |

Placement creates ordinary **Fit** clips. Each clip references one pass with reversible trims. At the original tempo it follows the recorded sample positions. A different duration changes pitch with speed. **D** gives you individual clip tools. After a manual clip edit the set may no longer match the saved choices exactly. In that case **K** protects the edited clips. Pick a free strip, move the window or explicitly replace the range. A linked pattern shares the edit across all its occurrences.

## Print and resample

On the tracker, press **P**. The current occurrence of the pattern is selected. To work on only a few rows, mark a block first with **b**. Print uses the row range and the strip at the cursor. On the panel, **a** selects the full song and **b** restores the starting range.

1. Set the source with **← →** or the mouse. Press **1** for the instrument before clips and strip processing. **2** combines the instrument and audio clips before the strip. **3** takes the post-fader signal before groups and shared sends return to the mix. **4** takes the limited master. The Source row also reaches both returns and the four groups.
2. Use **↑ ↓** or Tab to select a field. Arrows, drag, wheel or **/** adjust it. The start row is included, the end row is excluded and both are absolute song rows. Shift moves by a beat. With **r** for preroll the renderer starts at row zero, then trims what came before the selection. This preserves earlier effects, held notes and oscillator history. Allow up to 60 seconds of tail for releases and echoes. The file can be up to 15 minutes including tail.
3. **Space** renders and loops the selection using current unsaved edits. Press it again to stop. The display shows a waveform, sample peak and integrated loudness when measurable. The preview has short loop fades and clamps output at full scale. File samples keep their original float values. **w** forces a fresh preview, useful after replacing external media. **F8** stops or cancels. **Esc** leaves.
4. Choose a destination and press **Enter**. A preview is optional. Check the message about strip occupancy, layering or muting before committing. Use **Ctrl+Z** to undo placement. The media remains available for redo and reuse. **Ctrl+S** saves the project.

| Key | Destination |
| --- | --- |
| **c** | Add an arrangement clip at the start row. **l** allows layering on an occupied strip. **m** also mutes the whole source track, including outside the selected range. |
| **s** | Load a sample into an empty sampler or create a sampler on a free track. |
| **d** | Load an empty pad on an existing drum instrument or set up a new one on a free track. |
| **f** | Write only a project-local WAV. This is the default when all strips are in use. |

Studio writes new 48 kHz stereo float WAV files under `prints/` in the project. Existing filenames get a numbered neighbor. A background renderer checks the project before placement. Changing the sound or moving an assigned controller while rendering can invalidate a preview. Make sure `ion-song` is beside the terminal executable. Preview memory grows with duration, about 346 MB of samples for 15 minutes, plus temporary render buffers.

A printed clip uses its destination strip's routing and processing. Printing a master as a clip sends that audio through the master again. Muting an original strip can remove its send signal. A song clip stops at the end of the arrangement even if the file has a longer tail. For external MIDI sound modules, record the hardware's audio return first. For aligned tracks or a final delivery file use Export.

## Make a mixdown

**E** starts a separate local `ion-song` process on the revision saved at launch. You can continue editing while it works. Keep the executables together. Read warnings about missing samples or silence before delivering a file.

1. Select Full song, Pattern once at the current occurrence or Cursor to end. A range starts from a fresh engine state. Earlier attacks and prior effects tails are absent. Set the tail to give releases and ambience time to decay after the last row. The CLI accepts 0–60 seconds.
2. **a** saves and analyzes the mix at the current normalization settings without creating an output file. Check integrated loudness, estimated true peak, sample peak and maximum reported limiter reduction. Listen to the original project and adjust as needed.
3. Choose a fresh WAV path. Pick **24 PCM** or **16 PCM** for integer files with triangular dither. Choose **32 float** for further processing. Large WAV files use RF64. Use **Float files** to add mix stems, eight source files, or both beside the mix.
4. Optional **Normalize** measures the mix once into temporary storage and applies a constant gain. **Cap only** can attenuate peaks without bringing up quiet material. **LUFS + cap** aims for the loudness target. The smaller of the gain needed to reach the target and that allowed by the estimated peak cap wins. Check the reported gain, final measurements and warnings. A short or quiet signal can lack a gated measurement. The peak cap still works if the loudness target cannot be measured. Measurements precede integer quantization and dither.
5. Press **b** to save and render. Choose a new name for each pass. **i** exports MIDI notes and **Y** includes mapped CCs. See [MIDI file exchange](AGENTS.md#midi-file-exchange).

All float files start at the first requested frame and run through the tail. They include panning, fader, mute and solo decisions. They omit master processing and final normalization. The stereo mix compensates the limiter's 1 ms delay.

| Float files | Contents and use |
| --- | --- |
| Mix stems | A folder ending in ` stems` holds eight direct track contributions and both effects returns. Routing a track to a group, including via automation, adds four group files. A grouped track's direct file is silent while the group carries its signal. The direct and group files share any route transition. Sum this set at unity to recover the master input. Leave added sends off on reimport. |
| 8 sources | A folder ending in ` sources` holds the full output of each track after its fader and before grouping, including tracks that feed a muted group. Use these for a fresh mix. The levels report and track spectrum also use this signal. |
| Mix + sources | Both sets, made on the same pass. Keep them separate when summing to avoid duplicating a signal. |


### Follow levels through the song

Press **E a** to save and analyze. Press **h** after the analysis or a WAV render. The profile divides the whole export, including its tail, into 192 equal-time slices. The bright trace is the master after any export gain and before integer conversion. With **Peak** selected, the faint trace shows stereo RMS for context.

- Use **↑ ↓** or click a tab for sample peak, RMS, maximum momentary or short-term loudness, limiter reduction, stereo correlation or each channel’s RMS. A dash means silence, an undefined value or an incomplete measurement window. **g** finds the highest reading, or the lowest correlation. A negative correlation is a reason to check the sound in mono with **B a**.
- Move with **← →**, **Shift+← →** for ten slices, **Home**, **End** or **PgUp PgDn**. Click or drag in the graph. **+ −** changes the time scale. Seconds start at the beginning of the export. The row points to the sample peak, the limiter maximum or the approximate center for the other readings. Release tails point to the last playable row.
- **Space** auditions up to two beats on either side in the current project. This plays the live mix before export gain. Starting there can change sustained notes and effect tails. **Enter** goes to that row in the tracker. Use **F8** to stop.
- **n** pins a pass. Adjust the mix, return to **E** and press **a** to save and analyze again. The lilac trace is the pin. The difference is current minus pinned. **G** jumps to the largest absolute change among defined readings. Studio checks time and row boundaries before comparing. A pin lasts until **x**, a new pin, a project change or exit. **h** returns to the export settings.

The two loudness readings use trailing 400 ms and 3 s windows, refreshed every 100 ms. A slice shows the highest held reading during that time. The limiter reports its strongest reduction in each 64-frame block. Studio assigns that event to the slice containing the compensated peak. Normalization leaves this reduction unchanged. For intersample peaks see [Levels](#find-the-source-of-a-peak).

### Compare frequency balance

In **E**, the **Spectrum** field selects one post-fader signal for the next measurement. Choose Master to include the limiter and any gain from peak or loudness processing. A track or return shows its level going into the master. Press **a** to save and measure, or **b** to save and render. After completion press **z**.

The table shows the whole signal and 13 frequency ranges from DC to 24 kHz. Levels are RMS in dBFS. **c** switches between mid/side and left/right columns. **Power** is the band's share of total energy. **Side %** is the share within that band coming from the difference channel. **Corr** is the left/right correlation. Check bands with strongly negative correlation in **B** using the mono monitor. A dash indicates an undefined or silent measurement.

Press **n** to pin a measurement. Return with **z**, make a change, then measure again. Use the same range and tail to compare like for like. **Δ dB** shows the difference from the pinned result in each band. This also works for two different strips. **x** clears the pinned result. **Tab** shows peak locations.

### Find the source of a peak

After **a** or **b**, press **Tab** to open **Levels**. The first three lines give the locations of the largest estimated true peak, the largest sample peak and the greatest limiter reduction. The next ten show pre-master peaks, RMS over the full range including the tail, and correlation on each track and return. These rows are available even when no stem WAVs were requested.

Use Up and Down to pick a signal. **Enter** jumps to its measured peak in the tracker and selects the strip for a track reading. Time in seconds is relative to the export, while the row is absolute in the arrangement. A peak in an effect tail points to the last included row. If the arrangement has changed, press **Tab** to return to the report and **a** to measure again.
