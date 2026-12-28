# Third-party MIT code: Mutable Instruments (Emilie Gillet)

Vendored **byte-identical** (no edits, headers kept; the two resources extracts are marked below; one marked local change: `stmlib/utils/random.{h,cc}` keep the random state `thread_local` instead of a plain static (2026-11-02), so two Sessions rendering on two threads (plug-in instances, tests) never share it; the machines' own per-voice save/seed/restore of that state stays) for the physical-model machines RG-* and EL-* (`engine/fnaMiPhys.h`), for the MI-VA machine (`engine/fnaMiVa.h`) and the Plaits synth machines MI-VCF, MI-PD, MI-TERR, MI-STRM, MI-CHIP, MI-SHAP, MI-FM, MI-FOF, MI-ADD, MI-CHRD, MI-SWRM (`engine/fnaMiPlaitsSynth.h`).

| Upstream (GitHub, pichenettes) | Commit |
|---|---|
| `eurorack` (Plaits, Rings, Elements) | `f4cfa7697095a28d292bff758beb51deb49b5a86` |
| `stmlib` | `d18def816c51d1da0c108236928b2bbd25c17481` |

Licence: MIT, copyright Emilie Gillet (see `LICENSE-MUTABLE.txt`; the notice must ship with every build and with the product documentation).

## Files (path here = path upstream, relative to the eurorack root for `plaits/`, to the stmlib root for `stmlib/`)

* `plaits/dsp/dsp.h`, `plaits/dsp/engine/engine.h`, `plaits/dsp/engine/virtual_analog_engine.h`, `plaits/dsp/engine/virtual_analog_engine.cc`
* `plaits/dsp/oscillator/oscillator.h`, `variable_saw_oscillator.h`, `variable_shape_oscillator.h`
* `stmlib/stmlib.h`, `stmlib/dsp/dsp.h`, `stmlib/dsp/units.h`, `stmlib/dsp/units.cc` (the two pitch-ratio tables), `stmlib/dsp/parameter_interpolator.h`, `stmlib/dsp/polyblep.h`, `stmlib/utils/buffer_allocator.h`

* Plaits synth machines (2026-10-30): `plaits/dsp/engine2/{virtual_analog_vcf,phase_distortion,wave_terrain,string_machine,chiptune}_engine.{h,cc}`, `engine2/arpeggiator.h`,
  `plaits/dsp/engine/{waveshaping,fm,grain,additive,chord,swarm}_engine.{h,cc}`, `plaits/dsp/chords/chord_bank.{h,cc}`, `plaits/dsp/downsampler/4x_downsampler.h`,
  `plaits/dsp/fx/{ensemble,fx_engine}.h`, `plaits/dsp/oscillator/{grainlet,harmonic,nes_triangle,sine,string_synth,super_square,vosim,wavetable,z}_oscillator.h`,
  `plaits/resources.h`, `stmlib/dsp/{cosine_oscillator,filter,hysteresis_quantizer,rsqrt}.h`, `stmlib/utils/{dsp,random}.h`, `stmlib/utils/random.cc`
* `plaits/resources_tables.cc` is **an extract** of upstream `plaits/resources.cc` (lines 3123..4034, byte-identical, with the upstream header): only the numeric lookup tables
  (`lut_sine`, `lut_fm_frequency_quantizer`, `lut_fold`, `lut_fold_2`, `lut_stiffness`, `lut_svf_shift`, `lut_4x_downsampler_fir`, `lut_ws_*`, the table-of-tables). Left out: the three DX7
  `syx_bank_*` arrays and `fm_patches_table`, the LPC speech excitation `lut_lpc_excitation_pulse`, the `wav_integrated_waves` wavetables (docs/MACHINES.md 1.3). The wavetable symbol the wave terrain and
  chord engines reference is a silent same-size stand-in in `engine/fnaPlaitsWaveStub.cpp` (our file, not vendored); the adapter keeps its controls out of the range that reads it.

* Physical-model machines RG-MODAL, RG-STRING, RG-SYMP, RG-FMV and EL-MODAL, EL-BOWED (2026-10-31, `engine/fnaMiPhys.h`): the same eurorack commit.
  `rings/dsp/{dsp,patch,performance_state,limiter,note_filter,follower,plucker}.h`, `rings/dsp/{fm_voice,part,resonator,string}.{h,cc}`, `rings/dsp/fx/{fx_engine,reverb}.h`, `rings/resources.{h,cc}` (the whole file: numeric tables only);
  `elements/dsp/{dsp,patch}.h`, `elements/dsp/{exciter,multistage_envelope,ominous_voice,part,resonator,string,tube,voice}.{h,cc}`, `elements/dsp/fx/{diffuser,fx_engine,reverb}.h`,
  `elements/drivers/debug_pin.h` (a no-op under TEST), `elements/resources.h`; and from stmlib `dsp/{cosine_oscillator,delay_line,filter}.h` (`utils/random.{h,cc}` are listed above).
* `elements/resources_tables.cc` is **an extract** of upstream `elements/resources.cc` (lines 1..2351, byte-identical, with the upstream header): only the numeric lookup tables. Left out: `smp_sample_data`,
  `smp_noise_sample`, `smp_boundaries` and the tables of them (the sample exciter recordings, origin undocumented, docs/MACHINES.md 1.3). The three symbols the vendored `exciter.cc` links against are defined by
  `engine/fnaMiPhysElementsData.cc` (our file, not vendored: a white-noise table, a zero sample table, harmless boundaries); the adapter keeps the strike meta above the sample player's range.
* Not vendored on purpose from Rings and Elements: `test/`, `*.py`, `hardware_design`, drivers other than `debug_pin.h`, the string-synth and chorus/ensemble parts of Rings, the UI, settings and cv_scaler code.

## Modifications

`elements/dsp/part.cc` (2026-10-31, one guard, no longer byte-identical): `reverb_.Process(main, aux, size)` runs only when the reverb amount is not exactly 0. The reverb adds `(wet - dry) * amount` to each sample, so with amount 0 the output is the same bits; only the reverb's own state stops advancing, and the EL machines keep the amount at 0 (SPACE 0.1) so that state is never read. Proof: `fnaMiPhysTest` and the render hashes in docs/PERFORMANCE.md. Everything else is unchanged. The include root is `engine/third_party/mutable`. Not vendored on purpose: `plaits/resources.cc` (this engine needs none of its tables), anything under a `test/` folder and the python resource scripts (GPL), speech, six-op/DX7 data.

## Plaits noise, physical-modelling and drum engines (MI-NOIS, MI-PART, MI-STR, MI-MODL, MI-BD, MI-SD, MI-HH; `engine/fnaMiPlaits.h`)

Byte-identical, same commits as above. `plaits/dsp/engine/{noise,particle,string,modal,bass_drum,snare_drum,hi_hat}_engine.{h,cc}`,
`plaits/dsp/drums/{analog_bass_drum,analog_snare_drum,hi_hat,synthetic_bass_drum,synthetic_snare_drum}.h`,
`plaits/dsp/noise/{clocked_noise,dust,fractal_random_generator,particle,smooth_random_generator}.h`,
`plaits/dsp/physical_modelling/{delay_line.h, modal_voice.{h,cc}, resonator.{h,cc}, string.{h,cc}, string_voice.{h,cc}}`,
`plaits/dsp/fx/{diffuser,fx_engine,overdrive,sample_rate_reducer}.h`, `plaits/dsp/oscillator/sine_oscillator.h`, `stmlib/dsp/{cosine_oscillator,filter,rsqrt}.h`,
`stmlib/utils/{random.h,random.cc}`. The numeric tables they read (`lut_sine`, `lut_stiffness`, `lut_svf_shift`, ...) come from `plaits/resources_tables.cc`, the extract of the numeric `lut_*`
arrays of the excluded `plaits/resources.cc` (see the file's own header); the speech, wavetable and DX7 data of `resources.cc` are not vendored.

## Excluded folders and files (never vendored; `scripts/fna-mutable-check.sh` fails the build if one appears)

| Excluded | Why |
|---|---|
| `grids/` and every AVR module (`avrlib`, `avrlibx`, branches, edges, frames, kinks, links, streams) | GPL-3 |
| any `test/` or `tests/` folder | GPL-3 |
| `*.py` resource scripts | GPL-3 |
| `stmlib/third_party/STM`, `stmlib/programming/serial` | ST firmware licence; GPL (stm32loader) |
| `*/hardware_design` and panel artwork | CC-BY-SA 3.0, and the artwork is the author's mark |
| Plaits speech (`lpc_speech*`, `sam_speech*`), six-op FM banks (`*.syx`, `six_op*`) | third-party data under an MIT header (docs/MACHINES.md (Mutable Instruments machines, granular, effects and MIDI generators) 1.3) |
| Elements sample data, `waves.bin` wavetables | origin unconfirmed; cleared case by case, by amending the check and this table together |

Check: `scripts/fna-mutable-check.sh` (every vendored source file has the MIT grant and the upstream copyright line, no GPL text, the notice
and this file exist with an upstream commit, the notices and the About list credit Emilie Gillet). Adding a pack's files means adding rows to the file
list above and to `VENDOR.md`, then running the check.

Local edit (2026-11-01): `plaits/resources_tables.cc` `lookup_table_i32_table` has one `nullptr` entry (upstream: empty, an MSVC error C2466; the table is unreferenced).
Local edits (2026-11-01, MSVC): `stmlib/stmlib.h` defines `__attribute__(x)` away under MSVC; the empty lookup tables of `rings/resources.cc` and `elements/resources_tables.cc` get one `nullptr` entry (C2466); all unreferenced or unchanged in meaning.
Local edit (2026-11-01, MSVC link) reverted (2026-11-01): `elements/resources.h` declares the three sample symbols `extern const` again, as upstream; engine/fnaMiPhysElementsData.cc defines them const (MSVC and clang-cl mangle the constness, a declaration and a definition must agree).
