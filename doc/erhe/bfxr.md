# erhe_bfxr

Stability: experimental

## Purpose

Sound effects from bfxr assets. `erhe::bfxr` reads `.bfxr` and `.bcol` text and renders its sounds to samples, so a
program stores a few hundred bytes per sound and no WAV files. It is a C++ port of the synths of bfxr2
(https://github.com/increpare/bfxr2, MIT). It has no graphics, window, ImGui or audio device; the program plays the
samples with what it has.

## Status

`Synth::is_ported()` tells which of the 23 synths render. `parse_sound()`, `serialize_sound()` and `parse_collection()`
are declared and give an error until the file formats are written. The remaining work is in `doc/plans/bfxr.md`.

## Decoding a sound

`decoder.hpp` is all a program needs:

```cpp
std::string error;
const std::optional<erhe::bfxr::Sound> sound = erhe::bfxr::parse_sound(bfxr_text, error);
if (sound.has_value()) {
    const std::uint32_t random_seed = 1;
    const std::optional<std::vector<float>> samples = erhe::bfxr::render_sound(sound.value(), random_seed, error);
    // mono, erhe::bfxr::sample_rate
}
```

- A bad asset gives no value and a message in `error`. A parameter out of its range is clamped, an unknown one ignored.
- Some synths draw random numbers while they render. The same sound and seed give the same samples.
- All functions run on any thread and side by side. The only shared state is `get_definitions()`, which is made once at
  its first use and never changes.
- `initialize_logging()` (`bfxr_log.hpp`) comes first, after `erhe::log` and `erhe::file` are set up, as for the other
  erhe libraries.

## Key types

- `Synth` (`synth.hpp`): a synth with its parameters and locks: `set_param()`, `apply_params()` (with the migration of
  older files), presets by `call_generator()`, `randomize_params()`, `mutate_params()`, `render()`. `Preset_synth` is the
  base of the synths whose presets are recipes. `make_synth(name)` and `get_synth_names()` are in `synth_registry.hpp`.
- `IPhrase_synth`, `IMix_synth` (`synth_interfaces.hpp`): what only the editors of Jinglr and Mixr call.
- `Params`, `Parameter_value`, `Transition` (`parameter_value.hpp`): parameter values in insertion order.
- `Definitions`, `Synth_definition` (`definitions.hpp`): names, tooltips, parameters, templates and recipes.
- `generate_silhouette()` (`silhouette.hpp`): the bars of the waveform display.

## Data

`src/erhe/bfxr/data/` holds the definitions of the synths, the `.bcol` templates and the PureData patches, all written by
`scripts/bfxr_reference.py definitions` from a bfxr2 clone and not edited by hand. They are the only source of parameters,
presets and templates. The build compiles them into the library (`generate_embedded_data.py`, `embedded_data.hpp`).
The order of the keys matters: generation draws random numbers in that order.

## Numbers

The sounds match those of the JavaScript, so the synths compute as it does:

- `js_math.hpp` has the functions of `Math` and the integer conversions, and is used in place of `<cmath>`. Arithmetic is
  `double`; a store into a buffer is `js::fround()`.
- The library is compiled with `-ffp-contract=off`: a fused multiply-add gives other bits.
- `js_json.hpp` writes JSON text exactly as `JSON.stringify()`, since the parameters of Jinglr and Mixr hold JSON text.

## Porting a synth

A synth is one pair of files in `erhe_bfxr/synths/`. The `methods` list of its definition file names what to write; all
else comes from the definition. A port keeps the structure and the names of the JavaScript. `synths/birdr.cpp` is the
example to follow.

- Delete `is_ported()` from the pair. The parity test then runs the synth.
- `static DSP.render(p)` becomes `render()` with `const Params& p = get_params();`. `Sound_dsp` (`sound_dsp.hpp`) has
  `value()`, `rng()`, `make_buffer()` and `finish()`.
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
- `buffers`: every sample within 1e-5. It needs `ERHE_BFXR2_CLONE` (the path of a bfxr2 clone) and node, and is skipped
  without the variable. `Definitions.match_the_clone` compares the data files with the clone in the same way.

```bash
ERHE_BFXR2_CLONE=<bfxr2 clone> <build>/bin/erhe_bfxr_tests --gtest_filter='*Birdr*'
```

`BFXR_PARITY_CASE=<part of a case id>` runs only the cases whose id holds that text, and reports the test as skipped when
they pass. `scripts/bfxr_reference.py --help` describes the golden files.

## Dependencies

- **erhe libraries:** `erhe::log` (private), `erhe::verify` (private)
- **External:** nlohmann_json (public), fmt (private); Python 3 at build time

## Future work

`doc/plans/bfxr.md`.
