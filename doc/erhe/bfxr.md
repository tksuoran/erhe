# erhe_bfxr

Stability: experimental

## Purpose

Sound effects from bfxr assets. `erhe::bfxr` reads `.bfxr` and `.bcol` text and renders its sounds to samples, so a
program stores a few hundred bytes per sound and no WAV files. It is a C++ port of the synths of bfxr2
(https://github.com/increpare/bfxr2, MIT). It has no graphics, window, ImGui or audio device; the program plays the
samples with what it has.

## Decoding a sound

A program links `erhe::bfxr`; `decoder.hpp` is all it needs:

```cpp
#include "erhe_bfxr/decoder.hpp"

// A .bfxr text to mono samples at erhe::bfxr::sample_rate (44100 Hz), ready to play
[[nodiscard]] auto decode_bfxr(const std::string_view bfxr_text, std::string& error) -> std::vector<float>
{
    const std::optional<erhe::bfxr::Sound> sound = erhe::bfxr::parse_sound(bfxr_text, error);
    if (!sound.has_value()) {
        return {};
    }
    const std::uint32_t random_seed = 1;
    std::optional<std::vector<float>> samples = erhe::bfxr::render_sound(sound.value(), random_seed, error);
    if (!samples.has_value()) {
        return {};
    }
    for (float& sample : samples.value()) {
        sample = std::clamp(sample, -1.0f, 1.0f);
    }
    return std::move(samples.value());
}
```

A game calls this away from its frame, while it loads or on a worker thread, and hands the samples to its audio device.

- `parse_collection()` gives the current state of every sound of a `.bcol` text, and `serialize_sound()` the text of a
  `.bfxr` file.
- A bad asset gives no value and a message in `error`. A parameter out of its range is clamped, an unknown one ignored.
- Some synths draw random numbers while they render. The same sound and seed give the same samples.
- The player clamps the samples to -1..1: those of Footsteppr can leave it, up to 4 by its code.
- A render can take most of a second for a few sounds.
- All functions run on any thread and side by side. The shared state is tables that are made once, at their first use, and
  never change: `get_definitions()`, the PureData patches (`get_patch()`) and the cosine table of their oscillators, the
  preset families of Transfxr, the scales and rhythms of Jinglr, and the synth names of Mixr. The first call of any pays
  for the definitions.
- No set-up comes first. `initialize_logging()` (`bfxr_log.hpp`) is optional: it sends the library's log lines, which add
  detail to an error value, to the sinks of `erhe::log`; without it they are dropped. It needs `erhe::log` and
  `erhe::file` set up, as for the other erhe libraries. It replaces the logger that the other functions use, so the
  program calls it before it starts threads that decode.

## Files

A `.bfxr` text is one sound: `{synth_type, version, file_name, params}`, written as `Tab.serialize_params()` of bfxr2
writes it. A `.bcol` text is what `SaveLoad.serialize_collection()` writes: per synth the sounds with their current and
saved state, the selection, the two flags and the locks, and the active tab. `file_formats.hpp` gives all of it as a
`Collection`, for an editor.

- The reader brings parameters into the form `Synth::sanitize_params()` leaves them in: every parameter of the synth,
  migrated from older versions, finite and in range. The page keeps the raw values of a file in Bfxr and Footsteppr, so
  a file written from a `Collection` can differ from the one read.
- A record of a synth that no longer exists is kept and written back. `key_order` keeps the keys of a loaded file in
  their places.
- The active tab comes from `active_tab_name`, else from `active_tab_index`, which counts the `legacy_tabs` of the
  definitions; a retired name stands for the synth that replaced it.
- A synth record that is `null`, `false`, `0` or `""` is skipped, as on the page. Any other needs `files`. A
  `selected_file_index` that names none of them selects nothing, and an absent flag is off, both as after Open Data of
  the page. `locked_params` is what the file has: an editor puts it over the locks its synth holds.

## Key types

- `Synth` (`synth.hpp`): a synth with its parameters and locks: `set_param()`, `apply_params()` (with the migration of
  older files), presets by `call_generator()`, `randomize_params()`, `mutate_params()`, `render()`. A synth keeps no
  samples: an editor renders on another thread with a second `Synth` that has the same parameters (`set_params()`).
  `Preset_synth` is the base of the synths whose presets are recipes. `make_synth(name)` and `get_synth_names()` are in
  `synth_registry.hpp`.
- `IPhrase_synth`, `IMix_synth` (`synth_interfaces.hpp`): what only the editors of Jinglr and Mixr call.
- `Params`, `Parameter_value`, `Transition` (`parameter_value.hpp`): parameter values in insertion order.
- `Definitions`, `Synth_definition` (`definitions.hpp`): names, tooltips, parameters, templates and recipes.
- `generate_silhouette()` (`silhouette.hpp`): the bars of the waveform display.

## Data

`src/erhe/bfxr/data/` holds the definitions of the synths, the `.bcol` templates and the PureData patches, all written by
`scripts/bfxr_reference.py definitions` from a bfxr2 clone and not edited by hand. They are the only source of parameters,
presets and templates. The build compiles them and `LICENSE` into the library (`generate_embedded_data.py`, `embedded_data.hpp`).
`LICENSE` holds the licences of what the library takes from others: bfxr2, SfxrSynth and the AKWF waveforms;
`LICENSE-Footsteppr` those of Footsteppr: the footstep patches and Pure Data.
The order of the keys matters: generation draws random numbers in that order.

### A build without Footsteppr

`ERHE_BFXR_FOOTSTEPPR=OFF` leaves out Footsteppr, its patches, its PureData interpreter and `LICENSE-Footsteppr`
([../bfxr.md](../bfxr.md) "Footsteppr"). `is_left_out()` (`synth_registry.hpp`) tells such a synth from an unknown name. Then:

- `make_synth()` gives no synth for the name, and `get_synth_names()`, the definitions and the sources of Mixr do not have it.
- A `.bfxr` text of Footsteppr is refused with a message, and so is a sound of Mixr, also one in a `.bcol` text, that has a
  Footsteppr sound as a source, since Mixr would lose it.
- The Footsteppr record of a `.bcol` text is kept as those of retired synths are (`Collection::retired`), and written back.

The tests need the option, which configure checks.

## Numbers

The sounds match those of the JavaScript, so the synths compute as it does:

- `js_math.hpp` has the functions of `Math` and the integer conversions, and is used in place of `<cmath>`. Arithmetic is
  `double`; a store into a buffer is `js::fround()`.
- The library and its tests are compiled with `-ffp-contract=off`, since a fused multiply-add gives other bits, and with
  `/fp:precise` for MSVC, whose toolchain file sets `/fp:fast`.
- `js_json.hpp` writes JSON text exactly as `JSON.stringify()`, since the parameters of Jinglr and Mixr hold JSON text.
  `js::number_to_string()` is `String(x)` and `js::to_fixed()` is `x.toFixed(digits)`.
- Text from an asset is read by `js::parse()` alone, also the `sources` of Mixr and the `phrase` of Jinglr. It gives an
  error value for text that is no JSON, is nested deeper than `js::max_nesting` (the other functions recurse) or has an
  object of more than `js::max_object_keys` keys (each is looked up among the others). The largest object of a real file
  has about 45 keys.
- `js::parse()` reads what `JSON.parse()` reads: a number beyond `double`, such as `1e999`, is infinite, and a parameter
  then takes its default. Half of a surrogate pair, which JavaScript writes when it cuts a name, becomes U+FFFD.

## Porting a synth

These are the rules for a synth that bfxr2 adds. A synth is one pair of files in `erhe_bfxr/synths/`. The `methods` list of its definition file names what to write; all
else comes from the definition. A port keeps the structure and the names of the JavaScript. `synths/birdr.cpp` is the
example to follow.

- `static DSP.render(p)` becomes `render()` with `const Params& p = get_params();`. `Sound_dsp` (`sound_dsp.hpp`) has
  `value()`, `rng()`, `make_buffer()` and `finish()`.
- Every number is a `double`, as in JavaScript. `/` never has two integer operands: a loop index becomes `double` before
  it enters arithmetic, `static_cast<double>(i)`. Integer types are for loop counters, array indices and choices only.
- No subtraction of unsigned values: `length - 1`, `count - start` and the like are `double`, or signed where they are the
  bound of a loop, since they can be negative (`output.length - start` in Fractr).
- `>>> 0` is `js::to_uint32()` and `| 0` is `js::to_int32()`. The operand of any other `>>>` is a `std::uint32_t`; `<<`,
  `^` and `Math.imul()` are done on those types as well.
- A plain JavaScript array holds `double`, and so does every variable. Only a `Float32Array` is `std::vector<float>`:
  rounding anywhere else gives other samples.
- `Sound_dsp::value()` gives the fallback as it is. The `value` helper of Clonkr, Fractr, Riftr and Squishr clamps the
  fallback too: read the helper of the DSP before using `Sound_dsp::value()` for it. Machinr, Transfxr, Footsteppr and Bfxr
  have none and read the parameter.
- `Math.random()` is `math_random()`, passed in; `SoundDSP.rng(seed)` is a `Random` of the synth's own.
- C++ does not order the operands of an operator or the arguments of a call. An expression that draws two random numbers,
  or calls two functions that draw, becomes one statement per draw, in the order of the JavaScript.
- Added parentheses keep the grouping of JavaScript, left to right: `tau * f / rate` is `(tau * f) / rate`. Another
  grouping gives other bits.
- `set_param(a, b, true)` is `Locks::respect`; `set_param(a, b)` is `Locks::ignore`. `this.params.x = v` is
  `write_param()`, `this.locked_params[x]` is `is_lock_set()`, `this.params.x` and `get_param(x)` are `get_number()`.
- Randomize and Mutate, `generate_recipe()`, `after_recipe()`, `create_random_template()`, `param_is_disabled()`,
  `param_is_hidden()`, `format_transition_value()` and `tweenfunctions` (`evaluate_transition_curve()`) are virtual
  functions. Another `generate_` method is registered in the constructor with `add_generator()`.
- An index that can leave its array goes through `js::read()` (NaN, as `undefined`) or `js::write()` (no effect).
- A table that is built at run time is a function-local `static const`; there is no other static state.

## Parity test

`erhe_bfxr_tests` (`src/erhe/bfxr/test/`) runs the cases of `test/golden/cases/` through the `Synth` interface, one test
per synth and kind:

- `parameters`: the parameters after the steps of a case, exact, and the count of random numbers drawn. Randomize and
  Mutate of Bfxr use `Math.pow` and are held to 1e-12 relative.
- `fingerprints`: length, draw count, 16 samples and 32 RMS values, within 1e-5.
- `disabled_and_hidden_parameters` and `transition_texts`: what `param_is_disabled()`, `param_is_hidden()` and
  `format_transition_value()` tell the editor, exact.
- `parameters_are_migrated_as_by_the_page`: the `.bfxr` fixtures of the synth, with those of older versions, through
  `apply_params()`, exact.
- `buffers`: every sample within 1e-5. It prints the largest difference with its case and the share of bit-equal samples.
  It needs `ERHE_BFXR2_CLONE` (the path of a bfxr2 clone) and node, and is skipped without the variable.
  `Definitions.match_the_clone` compares the data files with the clone in the same way.

```bash
BFXR_REQUIRED_SYNTHS=Birdr ERHE_BFXR2_CLONE=<bfxr2 clone> <build>/bin/erhe_bfxr_tests --gtest_filter='*Birdr*'
```

The whole suite with the clone takes 4 minutes or more in one process, mostly for `buffers`: node and C++ each render
every case. ctest runs it as 12 shards in under a minute. `-V` shows the lines with the largest differences:

```bash
ERHE_BFXR2_CLONE=<bfxr2 clone> ctest --test-dir <build> -R '^erhe_bfxr_tests' -j 12 -V
```

`BFXR_REQUIRED_SYNTHS` lists synths, separated by commas, whose tests all have to run: the exit code is 1 when one is
skipped for any reason (no clone, `BFXR_PARITY_CASE`) or filtered out. In a run with shards each shard answers for its
own tests. The check of a port sets it, since a skipped test alone gives the exit code 0.

`BFXR_PARITY_CASE=<part of a case id>` runs only the cases whose id holds that text, and reports the test as skipped when
they pass. `scripts/bfxr_reference.py --help` describes the golden files. A limit of a DSP that no case reaches gets a case
in `c_limit_cases` of `scripts/bfxr_reference.js`.

## Dependencies

- **erhe libraries:** `erhe::log` (private), `erhe::verify` (private)
- **External:** nlohmann_json (public), fmt (private); Python 3 at build time

## Future work

`doc/plans/bfxr.md`.
