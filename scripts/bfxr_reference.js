// Node half of scripts/bfxr_reference.py; its --help describes the output.
// Loads the unmodified page scripts of a bfxr2 clone into a node:vm context.
'use strict';
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

const c_sample_count = 16;
const c_rms_count = 32;
const seeds_to = last => Array.from({length: last}, (entry, i) => i + 1);
// The presets of Bfxr are code with many branches; the other synths have recipes.
const preset_seeds = name => seeds_to((name === 'Bfxr') ? 8 : 3);
const change_seeds = name => seeds_to((name === 'Bfxr') ? 12 : 5);
const c_random_case_count = 30;
const c_transition_text_count = 40;

// ---- Numbers and text ----

const float_view = new DataView(new ArrayBuffer(8));

function to_hex_float(value) {
    if (typeof value !== 'number') throw new Error('Not a number: ' + value);
    if (Number.isNaN(value)) return 'nan';
    const sign = ((value < 0) || Object.is(value, -0)) ? '-' : '';
    if (!Number.isFinite(value)) return sign + 'inf';
    if (value === 0) return sign + '0x0p+0';
    float_view.setFloat64(0, value);
    const bits = float_view.getBigUint64(0);
    const biased_exponent = Number((bits >> 52n) & 0x7ffn);
    const digits = (bits & 0xfffffffffffffn).toString(16).padStart(13, '0').replace(/0+$/, '');
    const exponent = (biased_exponent === 0) ? -1022 : (biased_exponent - 1023);
    const lead = (biased_exponent === 0) ? '0x0' : '0x1';
    return sign + lead + (digits ? ('.' + digits) : '') + 'p' + ((exponent < 0) ? '' : '+') + exponent;
}

function from_hex_float(text) {
    if (text === 'nan') return NaN;
    const match = /^(-?)(?:(inf)|0x([01])(?:\.([0-9a-f]+))?p([+-]\d+))$/.exec(text);
    if (!match) throw new Error('Not a hexadecimal float: ' + text);
    const sign = match[1] ? -1 : 1;
    if (match[2]) return sign * Infinity;
    const digits = match[4] || '';
    const mantissa = parseInt(match[3] + digits, 16);
    // Two steps: a subnormal's total exponent is below what one power can hold.
    return sign * (mantissa * Math.pow(2, -4 * digits.length)) * Math.pow(2, Number(match[5]));
}

const hex_list = values => Array.from(values, to_hex_float).join(' ');

const ascii_json = value => JSON.stringify(value).replace(/[\u007f-\uffff]/g,
    c => '\\u' + c.charCodeAt(0).toString(16).padStart(4, '0'));

// JSON with every value that fits on one line kept on one line.
function format_json(value, indent = '') {
    const compact = ascii_json(value);
    if ((value === null) || (typeof value !== 'object') || ((indent.length + compact.length) <= 140)) return compact;
    const inner = indent + '  ';
    const items = Array.isArray(value)
        ? value.map(entry => inner + format_json(entry, inner))
        : Object.entries(value).filter(entry => entry[1] !== undefined)
            .map(([key, entry]) => inner + ascii_json(key) + ': ' + format_json(entry, inner));
    const [open, close] = Array.isArray(value) ? '[]' : '{}';
    return open + '\n' + items.join(',\n') + '\n' + indent + close;
}

// With the integer seed as its state, as tools/render/bfxr_context.js.
function mulberry32(state) {
    let a = state | 0;
    return () => {
        a = (a + 0x6D2B79F5) | 0;
        let t = Math.imul(a ^ (a >>> 15), 1 | a);
        t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
        return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
    };
}

// ---- The page ----

const page_scripts = new Map();

function load_scripts(clone) {
    if (page_scripts.size > 0) return page_scripts;
    const html = fs.readFileSync(path.join(clone, 'index.html'), 'utf8');
    for (const match of html.matchAll(/<script src="([^"?]+)[^"]*"/g)) {
        const name = match[1];
        if (name.startsWith('js/third_party/')) continue;
        page_scripts.set(name, new vm.Script(fs.readFileSync(path.join(clone, name), 'utf8'), {filename: name}));
    }
    return page_scripts;
}

// Answers every property, call and conversion, so page code that touches the DOM runs without one.
function make_dom_stub() {
    const stub = new Proxy(function() {}, {
        get(target, key) {
            if (key === Symbol.toPrimitive) return () => 0;
            if (key === Symbol.iterator) return () => [][Symbol.iterator]();
            return stub;
        },
        set() { return true; },
        has() { return true; },
        apply() { return stub; },
        construct() { return stub; }
    });
    return stub;
}

class Page {
    constructor(clone) {
        this.errors = [];
        this.draws = 0;
        const storage = new Map();
        this.context = vm.createContext({
            console: {log() {}, error: (...args) => { this.errors.push(args.join(' ')); }},
            document: make_dom_stub(),
            window: make_dom_stub(),
            localStorage: {setItem(k, v) { storage.set(k, v); }, getItem(k) { return storage.get(k); }}
        });
        for (const script of load_scripts(clone).values()) script.runInContext(this.context);
        this.run(`AUDIO_CONTEXT = {currentTime: 0, destination: {},
            createBuffer(channels, length) {
                const pcm = new Float32Array(length);
                return {getChannelData() { return pcm; }, copyToChannel(data) { pcm.set(data); }};
            },
            createBufferSource() { return {connect() {}, disconnect() {}, start() {}, stop() {}}; }};
            Tab.prototype.initialize_ui = function() {};
            Tab.prototype.redraw_waveform = function() {};`);
        this.math = this.run('Math');
        this.names = this.run(`({SaveLoad, SoundDSP, RealizedSound, Tab, SynthBase, Mixr, Transfxr, tabs,
            TEMPLATES_JSON, puredata_modules, puredata_functions, register_tabs, synth_display_name})`);
        this.seed(0);
        this.names.register_tabs();
        this.start_errors = this.errors.length;
    }

    run(code) { return vm.runInContext(code, this.context); }

    seed(state) {
        const random = mulberry32(state);
        this.draws = 0;
        this.math.random = () => {
            this.draws++;
            return random();
        };
    }

    // Restarts the page the way a user opens it, with a given random stream.
    restart(seed) {
        this.names.tabs.length = 0;
        this.names.SaveLoad.loaded_data = this.run('({})');
        this.run('localStorage').setItem('save_data', undefined);
        this.seed(seed);
        this.names.register_tabs();
    }

    tab(name) {
        const tab = Array.from(this.names.tabs).find(entry => entry.name === name);
        if (!tab) throw new Error('Unknown synth: ' + name);
        return tab;
    }

    make_synth(name) { return new (this.tab(name).synth.constructor)(); }

    synth_names() { return Array.from(this.names.tabs, tab => tab.name); }
}

// ---- Definitions ----

function check_keys(what, value, allowed) {
    for (const key of Object.keys(value)) {
        if (!allowed.includes(key)) throw new Error(`${what}: field "${key}" is not in the definition format`);
    }
}

function parameter_definition(synth_name, info) {
    if (Array.isArray(info)) {
        if (info.length > 7) throw new Error(synth_name + ': a range parameter has more fields than expected');
        return {type: 'RANGE', name: info[2], display_name: info[0], tooltip: info[1],
            default: info[3], min: info[4], max: info[5], header: info[6] === true};
    }
    const what = synth_name + '.' + info.name;
    const common = {type: info.type, name: info.name, display_name: info.display_name || '', tooltip: info.tooltip || ''};
    switch (info.type) {
        case 'TEXT':
            check_keys(what, info, ['type', 'name', 'display_name', 'default_value', 'max_length']);
            return {...common, default: info.default_value, max_length: info.max_length};
        case 'BUTTONSELECT':
            check_keys(what, info, ['type', 'name', 'display_name', 'tooltip', 'default_value', 'columns', 'header', 'values']);
            return {...common, default: info.default_value, columns: info.columns, header: info.header === true,
                values: Array.from(info.values, ([name, tooltip, value]) => ({name, tooltip, value}))};
        case 'KNOB_TRANSITION':
            check_keys(what, info, ['type', 'name', 'display_name', 'tooltip', 'default_value_l', 'default_value_r',
                'min', 'max', 'default_tween', 'curves']);
            return {...common, default: {start: info.default_value_l, end: info.default_value_r, curve: info.default_tween},
                min: info.min, max: info.max, curves: info.curves};
        default:
            throw new Error(`${what}: unknown parameter type ${info.type}`);
    }
}

function synth_definition(page, name) {
    const synth = page.make_synth(name);
    // The page replaces a synth's own display_name (Bouncr has one) by synth_display_name().
    const known = ['name', 'display_name', 'version', 'tooltip', 'canvas_bg_logo', 'header_properties', 'permalocked', 'hide_params',
        'param_info', 'templates', 'recipes', 'loop_preview', 'sound', 'sound_params', 'params', 'locked_params', 'batching'];
    for (const key of Object.keys(synth)) {
        if (!known.includes(key) && !((typeof synth[key] === 'function') && key.startsWith('generate_'))) {
            throw new Error(`${name}: property "${key}" is not in the definition format`);
        }
    }
    const parameters = Array.from(synth.param_info, info => parameter_definition(name, info));
    const names = parameters.map(entry => entry.name);
    const default_names = Object.keys(synth.default_params());
    if (JSON.stringify(names) !== JSON.stringify(default_names)) {
        throw new Error(`${name}: dumped parameters ${names} differ from default_params() ${default_names}`);
    }
    const definition = {
        name, display_name: page.tab(name).synth.display_name || name, version: synth.version, tooltip: synth.tooltip,
        loop_preview: synth.loop_preview === true,
        header_properties: synth.header_properties, permalocked: synth.permalocked, hide_params: synth.hide_params,
        parameters,
        templates: Array.from(synth.templates, ([label, tooltip, generator, file_name]) => ({name: label, tooltip, generator, file_name})),
        recipes: synth.recipes || []
    };
    if (name === 'Transfxr') {
        definition.preset_families = page.names.Transfxr.preset_families;
        definition.examples = page.names.Transfxr.examples;
    }
    // Behavior the port writes in C++; listed so that the definition check sees an added override.
    definition.methods = Object.getOwnPropertyNames(Object.getPrototypeOf(synth)).filter(key => key !== 'constructor');
    if (JSON.stringify(definition) !== JSON.stringify(JSON.parse(JSON.stringify(definition)))) throw new Error(name + ': not plain data');
    return definition;
}

function write_definitions(page, commit) {
    const files = {};
    const synths = page.synth_names();
    files['definitions/index.json'] = {source_commit: commit, synths, legacy_tabs: page.names.SaveLoad.legacy_tabs};
    for (const name of synths) files[`definitions/${name}.json`] = {source_commit: commit, ...synth_definition(page, name)};
    const result = Object.fromEntries(Object.entries(files).map(([name, value]) => [name, format_json(value) + '\n']));
    // pd_compile drops the carriage returns of the patches as well.
    for (const [name, patch] of Object.entries(page.names.puredata_modules)) {
        result[`puredata/${name}.pd`] = patch.replace(/\r/g, '');
    }
    return result;
}

// ---- Cases ----

function encode_value(info, value) {
    if (typeof value === 'number') return ((info && info.type) === 'BUTTONSELECT') ? value : to_hex_float(value);
    if ((value !== null) && (typeof value === 'object')) {
        return {start: to_hex_float(value.start), end: to_hex_float(value.end), curve: value.curve};
    }
    return value;
}

function decode_value(info, value) {
    if (typeof value === 'number') return value;
    if (typeof value === 'object') return {start: from_hex_float(value.start), end: from_hex_float(value.end), curve: value.curve};
    return (info.type === 'TEXT') ? value : from_hex_float(value);
}

function parameter_info(synth, name) { return Array.from(synth.param_info).find(info => (Array.isArray(info) ? info[2] : info.name) === name); }

function encode_params(synth, defaults) {
    const result = {};
    for (const [name, value] of Object.entries(synth.params)) {
        if (defaults && (JSON.stringify(value) === JSON.stringify(defaults[name]))) continue;
        result[name] = encode_value(parameter_info(synth, name), value);
    }
    return result;
}

function run_step(page, synth, step, result) {
    if (step.set) {
        const info = parameter_info(synth, step.set);
        synth.set_param(step.set, decode_value(info, step.value));
    } else if (step.lock) {
        for (const name of step.lock) synth.set_locked_param(name, true);
    } else {
        // An argument {synth, steps} is another synth after its steps, as "Mix this sound" passes one.
        const args = (step.args || []).map(arg => {
            if (!arg || !arg.steps) return arg;
            const other = page.make_synth(arg.synth);
            for (const other_step of arg.steps) run_step(page, other, other_step, {});
            return other;
        });
        const returned = synth[step.call](...args);
        if (step.call === 'create_random_template') result.template_name = returned[0];
    }
}

function run_case(page, synth_name, id, seed, steps) {
    const synth = page.make_synth(synth_name);
    const result = {synth, id, seed, steps};
    page.seed(seed);
    for (const step of steps) run_step(page, synth, step, result);
    result.generate_draws = page.draws;
    page.seed(seed);
    result.buffer = synth.render();
    result.render_draws = page.draws;
    if (!result.buffer) throw new Error(`${synth_name}/${id}: no buffer`);
    return result;
}

function same_buffer(a, b) {
    return Buffer.from(a.buffer, a.byteOffset, a.byteLength).equals(Buffer.from(b.buffer, b.byteOffset, b.byteLength));
}

// Long and loud enough for a comparison of its samples to mean something.
function is_audible(buffer) { return (buffer.length >= 1000) && buffer.some(value => Math.abs(value) > 0.001); }

function fingerprint(buffer) {
    const length = buffer.length;
    if (length === 0) return {length, samples: '', rms: ''};
    const samples = [];
    for (let i = 0; i < c_sample_count; i++) samples.push(buffer[Math.floor(((2 * i + 1) * length) / (2 * c_sample_count))]);
    const rms = [];
    for (let i = 0; i < c_rms_count; i++) {
        const begin = Math.floor((i * length) / c_rms_count);
        const end = Math.floor(((i + 1) * length) / c_rms_count);
        let sum = 0;
        for (let j = begin; j < end; j++) sum += buffer[j] * buffer[j];
        rms.push(Math.fround(Math.sqrt(sum / Math.max(1, end - begin))));
    }
    return {length, samples: hex_list(samples), rms: hex_list(rms)};
}

const set_all = values => Object.entries(values).map(([name, value]) => ({set: name, value}));

const mix = (...sources) => set_all({sources: JSON.stringify(sources)});

// Settings that reach a limit or branch the other cases miss: [id, steps, seed]. Numbers are encoded later.
const c_limit_cases = {
    Bfxr: [
        ['low_laser', [{call: 'generate_laser_shoot'}], 17],
        ['rectify/low_filter', [...set_all({waveType: 11, attackTime: 0, sustainTime: 0, decayTime: 0.03, frequency_start: 0.9,
            frequency_slide: 0.4, lpFilterCutoff: 0.05, lpFilterCutoffSweep: -0.5}), {lock: ['frequency_start']}, {call: 'mutate_params'}]],
        ['rectify/square', [...set_all({waveType: 0, squareDuty: 0.95, frequency_start: 0.1, frequency_slide: -0.4}),
            {lock: ['frequency_start']}, {call: 'mutate_params'}]]
    ],
    Birdr: [
        ...[0, 3, 4].map(voice => ['short_syllables/' + voice, set_all({voice, duration: 0.15, syllables: 16, gap: 0.85, rhythm: 1})]),
        ...[0, 1].map(voice => ['frequency_cap/' + voice, set_all({voice, pitch: 1, sweep: 1, arch: 1, variation: 1, duet: 1})])
    ],
    Crittr: [
        ...[0, 6, 7].map(voice => ['short_calls/' + voice, set_all({voice, duration: 0.15, calls: 12, gap: 0.85})]),
        ['resonance_cap', set_all({voice: 3, size: 0, morph: 1, calls: 4})]
    ],
    Fractr: [['split_after_the_end', set_all({material: 7, duration: 0.15, stress: 1})]],
    Glitchr: [['uncrushed_bit_errors', set_all({mode: 3, crush: 0, chaos: 1})]],
    Jinglr: [
        ...[0, 1, 2, 3, 4, 5, 6, 7].map(instrument => ['short_high_notes/' + instrument, set_all({instrument, octave: 6, key: 11, tempo: 220,
            swing: 0.6, decay: 0, brightness: 1, phrase: '[{"degree":14,"beats":0.25},{"degree":13,"beats":0.25},{"degree":0,"beats":0.25}]'})]),
        ['edited_phrase', set_all({phrase: '[{"degree":-7,"beats":0.1},{"degree":null,"beats":1},{"degree":99,"beats":9},{"degree":-99},'
            + '{"beats":0.6},null,3,{"degree":2.5,"beats":0.375},{"degree":-0.5,"beats":0.25},{"degree":"x","beats":"y"},{},[],{"degree":1}]'})],
        // A preset that gives the melody it finds searches for another one.
        ['repeated_preset', [{call: 'generate_confirm'}, {call: 'generate_confirm'}], 9],
        ['unreadable_phrase', set_all({phrase: 'not json'})],
        ['empty_phrase', set_all({phrase: '[]'})]
    ],
    Mixr: [
        ['longest', mix({synth: 'Jinglr', params: {tempo: 60, instrument: 2, phrase: JSON.stringify(Array(12).fill({degree: 0, beats: 2}))}})],
        ['shortest', mix({synth: 'Bfxr', params: {attackTime: 0, sustainTime: 0, decayTime: 0.03}})],
        // What a damaged or hostile file can hold.
        ['mix_in_a_mix', mix({synth: 'Mixr', params: {sources: '[{"synth":"Birdr"}]'}}, {synth: 'Birdr'})],
        ['wrong_types', mix({synth: 'Bfxr', name: '', params: {waveType: 'x', masterVolume: null, sustainTime: 1e300, frequency_start: -1e300,
            decayTime: [1], attackTime: {start: 1}, unknown: 1}, generator: 5, renderSeed: 1e300}, {synth: 'Transfxr', name: {}, params: {pitch: 5,
            tone: {start: 'x', end: 1e300, curve: 7}, vibrato: null, level: [], duration: '2'}, generator: '*', selectedGenerator: [], renderSeed: null})],
        ['wrong_params', mix({synth: 'Footsteppr', params: 'text'}, {synth: 'Jinglr', params: [1, 2]})],
        ['no_sources', mix('Birdr', 7)],
        ['unusable_slots', mix(false, {synth: ['Birdr'], params: {}}, {synth: 'Birdr'})],
        ['object_for_sources', set_all({sources: '{"0":{"synth":"Birdr"}}'})],
        ['clamped', [...mix({synth: 'Bfxr', params: {masterVolume: 1}}, {synth: 'Birdr', params: {masterVolume: 1}}),
            ...set_all({masterVolume: 1, balance: 0})]]
    ],
    Pluckr: [['shortest_string', set_all({material: 4, pitch: 1, strings: 8, inharmonic: 1, seed: 0.53125})]],
    Riftr: [
        ['largest_gain', set_all({seed: 0.125, excitation: 4, duration: 0.3, pitch: 0.328125, bend: 0.5, space: 1, feedback: 0.5,
            dispersion: 0.5, motion: 0.125, field: 0.5, reverse: 0.5})],
        ['no_gain', set_all({seed: 0.125, excitation: 1, duration: 1.05, pitch: 0.234375, bend: -0.75, space: 0.25, feedback: 1,
            dispersion: 0.375, motion: 0.75, field: 0.75})]
    ],
    Signlr: [
        ['frequency_cap', set_all({encoding: 2, carrier: 1, deviation: 1, drift: -1, corruption: 1, symbols: 1})],
        ['frequency_floor', set_all({encoding: 2, carrier: 0, deviation: 1, drift: 1, corruption: 1})]
    ]
};

const mix_sound = (slot, synth, call, name) => ({call: 'set_source', args: [slot, {synth, steps: [{call}]}, name]});

// Inputs of the phrase and mix editors, and a choice only old files hold.
function editor_cases(page, name) {
    if (name === 'Jinglr') {
        return [['editor/reseed_melody', [{call: 'generate_phrase', args: [true]}]],
            ...[0, 1, 2, 3, 4, 5, 6, 7].map(type => ['editor/reseed_instrument/' + type, [{call: 'generate_instrument', args: [type]}]])];
    }
    if (name === 'Fractr') return [['old_file/material/4', [{set: 'material', value: 4}]]];
    if (name !== 'Mixr') return [];
    const sources = Array.from(page.names.Mixr.sources(), entry => entry.name);
    const both = [{call: 'set_generator', args: [0, 'Birdr', '*']}, {call: 'set_generator', args: [1, 'Clonkr', '*']}];
    // A sound copied by "Mix this sound" has no render seed, so the seed parameter of the mix is heard.
    const noise = page.make_synth('Bfxr');
    noise.set_param('waveType', 3);
    const copied = {set: 'sources', value: JSON.stringify([{synth: 'Bfxr', name: 'Noise', params: noise.params}])};
    return [['editor/copied_sound/seed_min', [copied, {set: 'seed', value: to_hex_float(0)}]],
        ['editor/copied_sound/seed_max', [copied, {set: 'seed', value: to_hex_float(1)}]],
        ...sources.map((source, i) => ['editor/source/' + source, [{call: 'set_generator', args: [i % 2, source, '*']}]]),
        ['editor/regenerate_source', [...both, {call: 'regenerate_source', args: [1]}]],
        ['editor/regenerate_both', [...both, {call: 'regenerate_both'}]],
        ['editor/named_generator', [{call: 'set_generator', args: [0, 'Birdr', 'generate_crow']}, {call: 'regenerate_source', args: [0]}]],
        ['editor/regenerate_copied_sound', [copied, {call: 'regenerate_source', args: [0]}, {call: 'regenerate_both'}]],
        ['editor/mutate_beside_empty_slot', [both[1], {call: 'mutate_params'}]],
        ['editor/unknown_generator', [...both, {call: 'set_generator', args: [0, 'Chattr', '*']}, {call: 'set_generator', args: [1, 'Clonkr', 'none']}]],
        ['editor/locked_sources', [...both, {lock: ['sources']}, {call: 'regenerate_both'}, {call: 'regenerate_source', args: [0]},
            {call: 'mutate_params'}, {call: 'set_generator', args: [1, 'Clonkr', '*']}]],
        ['mix_sound/first_slot', [mix_sound(0, 'Birdr', 'generate_crow', 'Crow #1')]],
        ['mix_sound/second_slot', [mix_sound(1, 'Footsteppr', 'randomize_params', 'Steps')]],
        ['mix_sound/both_slots', [mix_sound(0, 'Bfxr', 'generate_pickup_coin', 'Coin "1"\n\u00e4'), mix_sound(1, 'Jinglr', 'generate_confirm', 'x'.repeat(70))]],
        ['mix_sound/transitions', [mix_sound(0, 'Transfxr', 'create_random_template', '')]],
        ['mix_sound/over_generated', [...both, {lock: ['sources']}, mix_sound(0, 'Clonkr', 'randomize_params', 'Mine')]],
        ['mix_sound/regenerate', [both[1], mix_sound(0, 'Birdr', 'generate_crow', 'Crow'), {call: 'regenerate_both'}]],
        ['mix_sound/mix_is_refused', [both[0], mix_sound(1, 'Mixr', 'randomize_params', 'Mix')]],
        ['editor/empty_slot', [...both, {call: 'set_source', args: [0, null]}]]];
}

function set_steps(synth) {
    const result = [];
    for (const info of synth.param_info) {
        const entry = synth.get_param_normalized(info);
        const name = entry.name;
        if (entry.type === 'RANGE') {
            result.push([`set/${name}/min`, {set: name, value: to_hex_float(entry.min_value)}]);
            result.push([`set/${name}/max`, {set: name, value: to_hex_float(entry.max_value)}]);
        } else if (entry.type === 'BUTTONSELECT') {
            for (const option of info.values) result.push([`set/${name}/${option[2]}`, {set: name, value: option[2]}]);
        } else if (entry.type === 'KNOB_TRANSITION') {
            const start = info.default_value_l, end = info.default_value_r, curve = info.default_tween;
            const add = (id, value) => result.push([`set/${name}/${id}`, {set: name, value: encode_value(info, value)}]);
            add('start_min', {start: info.min, end, curve});
            add('start_max', {start: info.max, end, curve});
            add('end_min', {start, end: info.min, curve});
            add('end_max', {start, end: info.max, curve});
            for (const other of info.curves) add('curve/' + other.replace(/ /g, '_'), {start, end, curve: other});
        }
    }
    return result;
}

// One step per parameter; pick(info) gives a value for a normalized parameter.
function steps_for_all(synth, pick) {
    return Array.from(synth.param_info).filter(info => info.type !== 'TEXT').map(info => {
        const entry = synth.get_param_normalized(info);
        return {set: entry.name, value: encode_value(info, pick(entry, info))};
    });
}

// Cases that set every parameter, for the limits and branches that need several at once.
function combined_cases(synth, name) {
    // Without its two sources a mix is silent.
    const start = index => (name === 'Mixr') ? [{call: synth.templates[index % synth.recipes.length][2]}] : [];
    const extreme = field => steps_for_all(synth, (entry, info) => {
        if (entry.name === 'masterVolume') return entry.max_value;
        if (entry.type === 'BUTTONSELECT') return info.values.at((field === 'min_value') ? 0 : -1)[2];
        if (entry.type === 'KNOB_TRANSITION') return {start: entry[field], end: entry[field], curve: info.default_tween};
        return entry[field];
    });
    const result = [['all/min', [...start(0), ...extreme('min_value')]], ['all/max', [...start(0), ...extreme('max_value')]]];
    for (let index = 1; index <= c_random_case_count; index++) {
        const random = mulberry32(index);
        const choose = list => list[Math.floor(random() * list.length)];
        // Multiples of 1/1024 keep the hexadecimal text short.
        const number = entry => Math.min(entry.max_value, Math.max(entry.min_value,
            Math.round((entry.min_value + random() * (entry.max_value - entry.min_value)) * 1024) / 1024));
        result.push(['all/random/' + index, [...start(index), ...steps_for_all(synth, (entry, info) => {
            if (entry.type === 'BUTTONSELECT') return choose(info.values)[2];
            if (entry.type === 'KNOB_TRANSITION') return {start: number(entry), end: number(entry), curve: choose(info.curves)};
            return number(entry);
        })]]);
    }
    const limits = (c_limit_cases[name] || []).map(([id, steps, seed]) => ['limit/' + id,
        steps.map(step => step.set ? {...step, value: encode_value(parameter_info(synth, step.set), step.value)} : step), seed]);
    return [...result, ...limits];
}

function synth_cases(page, name, log) {
    const cases = [];
    const same_as_defaults = [];
    const add = (id, seed, steps) => cases.push(run_case(page, name, id, seed, steps));
    const synth = page.make_synth(name);
    const defaults_text = JSON.stringify(synth.params);

    add('defaults', 1, []);
    const defaults = cases[0];
    for (const seed of seeds_to(3)) add('start/' + seed, seed, [{call: 'create_random_template'}]);
    const presets = Array.from(synth.templates, entry => entry[2]).filter(entry => !['randomize_params', 'mutate_params'].includes(entry));
    for (const preset of presets) for (const seed of preset_seeds(name)) add(`preset/${preset}/${seed}`, seed, [{call: preset}]);
    const mutate = [{call: 'create_random_template'}, {call: 'mutate_params'}];
    for (const seed of change_seeds(name)) add('randomize/' + seed, seed, [{call: 'randomize_params'}]);
    for (const seed of change_seeds(name)) add('mutate/' + seed, seed, mutate);

    // Locks change which random numbers are drawn and which values are kept.
    const lock = {lock: Object.keys(synth.params).filter((entry, i) => ((i % 2) === 1) && !synth.permalocked.includes(entry))};
    add('locked/randomize', 1, [lock, {call: 'randomize_params'}]);
    add('locked/mutate', 1, [lock, ...mutate]);
    if (presets.length > 0) add('locked/preset', 1, [lock, {call: presets[0]}]);

    // A control that is silent at the defaults gets the first other setting in which it is heard.
    const steps = set_steps(synth);
    const middles = Array.from(synth.param_info).filter(info => Array.isArray(info))
        .map(info => ({set: info[2], value: to_hex_float((info[4] + info[5]) / 2)}));
    const contexts = [...steps.filter(entry => typeof entry[1].value === 'number'), ...steps.filter(entry => typeof entry[1].value !== 'number')]
        .map(entry => entry[1]).concat(presets.map(call => ({call})), middles);
    const context_buffers = new Map();
    const context_buffer = (context, i) => {
        if (!context_buffers.has(i)) context_buffers.set(i, run_case(page, name, 'context', 1, [context]).buffer);
        return context_buffers.get(i);
    };
    for (const [id, step] of steps) {
        let entry = run_case(page, name, id, 1, [step]);
        if (JSON.stringify(entry.synth.params) === defaults_text) {
            same_as_defaults.push(id);
            continue;
        }
        if (same_buffer(entry.buffer, defaults.buffer)) {
            let heard = null;
            for (let i = 0; i < contexts.length; i++) {
                if ((contexts[i].set === step.set) || !is_audible(context_buffer(contexts[i], i))) continue;
                const candidate = run_case(page, name, id, 1, [contexts[i], step]);
                if (same_buffer(candidate.buffer, context_buffer(contexts[i], i))) continue;
                heard = heard || candidate;
                if (!is_audible(candidate.buffer)) continue;
                heard = candidate;
                break;
            }
            if (heard) entry = heard;
            else log.push(`${name}/${id}: no setting found in which this value changes the sound`);
        }
        cases.push(entry);
    }
    for (const [id, extra] of editor_cases(page, name)) add(id, 1, extra);
    for (const [id, extra, seed] of combined_cases(synth, name)) add(id, seed || 1, extra);
    return {cases, same_as_defaults};
}

// What the editor asks after a case; an empty list is left out.
function editor_state(synth) {
    const names = is_true => {
        const list = Object.keys(synth.params).filter(is_true);
        return (list.length > 0) ? list : undefined;
    };
    return {disabled: names(name => synth.param_is_disabled(name)),
        hidden: synth.param_is_hidden ? names(name => synth.param_is_hidden(name)) : undefined};
}

// The text of each transition parameter from its minimum to its maximum.
function transition_texts(synth) {
    const result = {};
    for (const info of synth.param_info) {
        if (info.type !== 'KNOB_TRANSITION') continue;
        const at = i => info.min + (info.max - info.min) * i / c_transition_text_count;
        const values = Array.from({length: c_transition_text_count + 1}, (entry, i) => at(i));
        result[info.name] = {values: values.map(to_hex_float).join(' '), texts: values.map(value => synth.format_transition_value(info.name, value))};
    }
    return (Object.keys(result).length > 0) ? result : undefined;
}

function write_cases(page, commit, name, log) {
    const {cases, same_as_defaults} = synth_cases(page, name, log);
    const transition_values = transition_texts(page.make_synth(name));
    const lines = cases.map(entry => {
        const defaults = (entry.id === 'defaults') ? null : entry.synth.default_params();
        if (entry.buffer.some(value => !Number.isFinite(value))) log.push(`${name}/${entry.id}: samples that are not finite`);
        return {id: entry.id, seed: entry.seed, steps: entry.steps, template_name: entry.template_name,
            generate_draws: entry.generate_draws, params: encode_params(entry.synth, defaults), ...editor_state(entry.synth),
            render_draws: entry.render_draws, ...fingerprint(entry.buffer)};
    });
    if (new Set(lines.map(entry => entry.id)).size !== lines.length) throw new Error(name + ': case ids are not unique');
    return {[`cases/${name}.json`]: format_json({source_commit: commit, synth: name, same_as_defaults, transition_values, cases: lines}) + '\n'};
}

function buffer_record(page, golden_dir, full_id) {
    const slash = full_id.indexOf('/');
    const name = full_id.slice(0, slash);
    const id = full_id.slice(slash + 1);
    if (!page_scripts.has('golden/' + name)) {
        page_scripts.set('golden/' + name, JSON.parse(fs.readFileSync(path.join(golden_dir, 'cases', name + '.json'), 'utf8')));
    }
    const golden = page_scripts.get('golden/' + name).cases.find(entry => entry.id === id);
    if (!golden) throw new Error('Unknown case: ' + full_id);
    const entry = run_case(page, name, id, golden.seed, golden.steps);
    const params = encode_params(entry.synth, (id === 'defaults') ? null : entry.synth.default_params());
    if (JSON.stringify(params) !== JSON.stringify(golden.params)) throw new Error(full_id + ': parameters differ from the golden data');
    const label = Buffer.from(full_id, 'ascii');
    const record = Buffer.alloc(8 + label.length + 4 * entry.buffer.length);
    record.writeUInt32LE(label.length, 0);
    label.copy(record, 4);
    record.writeUInt32LE(entry.buffer.length, 4 + label.length);
    entry.buffer.forEach((value, i) => record.writeFloatLE(value, 8 + label.length + 4 * i));
    return record;
}

// ---- Files ----

// What a migration sets where that is not the default.
const c_migrated_values = {Transfxr: {waveTo: [-1, 7]}, Breathr: {mode: [1]}};

// Gives each parameter that holds what a migration would set another value, so that the migration is seen.
function leave_migrated_values(synth) {
    const defaults = synth.default_params();
    for (const info of synth.param_info) {
        const {name, type, min_value, max_value} = synth.get_param_normalized(info);
        const value = synth.params[name];
        const migrated = (c_migrated_values[synth.name] || {})[name] || [defaults[name]];
        if ((type === 'TEXT') || !migrated.some(entry => JSON.stringify(entry) === JSON.stringify(value))) continue;
        const middle = (min_value + max_value) / 2;
        if (type === 'BUTTONSELECT') synth.set_param(name, info.values.find(option => !migrated.includes(option[2]))[2]);
        else if (type === 'RANGE') synth.set_param(name, (value + ((value < middle) ? max_value : min_value)) / 2);
        else synth.set_param(name, {start: middle, end: middle, curve: info.curves.find(curve => curve !== value.curve)});
    }
}

// What the page holds after it opened a .bfxr or .bcol text.
function load_text(page, text, is_collection) {
    const SaveLoad = page.names.SaveLoad;
    const tabs = Array.from(page.names.tabs);
    const active = () => tabs.find(tab => tab.active).name;
    if (!is_collection) {
        const tab = tabs.find(entry => entry.name === JSON.parse(text).synth_type);
        const before = tab ? encode_params(tab.synth) : undefined;
        SaveLoad.load_serialized_synth(text);
        if (!tab) return {synth: null, active_tab: active()};
        const file = tab.files[tab.selected_file_index];
        return {synth: tab.name, active_tab: active(), sound_name: file[0], before, after: encode_params(tab.synth),
            current: file[1], saved: file[2]};
    }
    const data = JSON.parse(text);
    SaveLoad.load_serialized_collection(text);
    const synths = {};
    for (const tab of tabs) {
        if (!data[tab.name]) continue;
        synths[tab.name] = {files: Array.from(tab.files, file => ({name: file[0], modified: file[1] !== file[2]})),
            selected_file_index: tab.selected_file_index, create_new_sound: tab.create_new_sound, play_on_change: tab.play_on_change,
            locked: Object.keys(tab.synth.locked_params).filter(key => tab.synth.locked_params[key]),
            selected_params: encode_params(tab.synth)};
    }
    const saved = JSON.parse(SaveLoad.serialize_collection());
    return {active_tab: active(), synths, saved_keys: Object.keys(saved)};
}

function sound_text(synth_type, version, file_name, params) {
    return JSON.stringify({synth_type, version, file_name, params}, null, 2);
}

function without(params, names, changes = {}) {
    const result = {...params};
    for (const name of names) delete result[name];
    return {...result, ...changes};
}

function old_sound_texts(page) {
    const snapshot = name => {
        const synth = page.make_synth(name);
        page.seed(1);
        synth.create_random_template();
        return {...synth.params};
    };
    const noise = {start: 0.2, end: 0.6, curve: 'Linear'};
    const cases = [
        ['transfxr_noise', 'Transfxr', without(snapshot('Transfxr'), ['waveTo', 'morph'], {noise})],
        ['transfxr_noise_no_morph_target', 'Transfxr', without(snapshot('Transfxr'), [], {waveTo: -1, noise})],
        ['jinglr_no_instrument_seed', 'Jinglr', without(snapshot('Jinglr'), ['instrumentSeed'])],
        ['breathr_no_mode', 'Breathr', without(snapshot('Breathr'), ['mode', 'direction', 'source'])],
        ['pluckr_no_material', 'Pluckr', without(snapshot('Pluckr'), ['vibrato', 'tremolo', 'tremoloRate', 'material'])],
        ['pluckr_gravity', 'Pluckr', without(snapshot('Pluckr'), ['vibrato', 'tremolo', 'tremoloRate'], {material: 5})],
        ['fractr_no_stress', 'Fractr', without(snapshot('Fractr'), ['shards', 'stress', 'fracture'])],
        ['fractr_pixel', 'Fractr', without(snapshot('Fractr'), ['shards'], {material: 4})],
        ['boomr_no_mechanism', 'Boomr', without(snapshot('Boomr'), ['gas', 'aftershock', 'rubbleSize', 'mechanism', 'space'])],
        ['bouncr_no_surface', 'Bouncr', without(snapshot('Bouncr'), ['surface', 'force', 'tail'])],
        ['glitchr_no_mode', 'Glitchr', without(snapshot('Glitchr'), ['mode'])],
        // A noise that is silent, not needed or no transition is not a morph.
        ['transfxr_noise_end_only', 'Transfxr', without(snapshot('Transfxr'), ['waveTo', 'morph'], {noise: {...noise, start: 0}})],
        ['transfxr_noise_silent', 'Transfxr', without(snapshot('Transfxr'), ['waveTo', 'morph'], {noise: {...noise, start: 0, end: 0}})],
        ['transfxr_noise_and_morph', 'Transfxr', without(snapshot('Transfxr'), [], {waveTo: 3, noise})],
        ['transfxr_noise_number', 'Transfxr', without(snapshot('Transfxr'), ['waveTo', 'morph'], {noise: 0.5})],
        ['transfxr_no_morph', 'Transfxr', without(snapshot('Transfxr'), ['morph'])],
        // Some files hold a part of the later parameters, and each one is filled in on its own.
        ['breathr_no_direction', 'Breathr', without(snapshot('Breathr'), ['mode', 'direction'], {source: 2})],
        ['pluckr_no_vibrato', 'Pluckr', without(snapshot('Pluckr'), ['vibrato'], {material: 2, tremolo: 0.5, tremoloRate: 3})],
        ['pluckr_gravity_tremolo', 'Pluckr', without(snapshot('Pluckr'), [], {material: 5, tremolo: 0.75, tremoloRate: null})],
        ['boomr_no_gas', 'Boomr', without(snapshot('Boomr'), ['gas', 'aftershock', 'rubbleSize'], {mechanism: 3, space: 0.75})],
        ['bouncr_no_tail', 'Bouncr', without(snapshot('Bouncr'), ['tail'], {surface: 2, force: 0.25})],
        // A text without all of the early parameters is an edit, which leaves the others as they are.
        ...[['transfxr', {tone: noise}], ['jinglr', {seed: 0.5, instrument: 3}], ['breathr', {effort: 0.25}],
            ['pluckr', {material: 5, pitch: 0.25}], ['fractr', {material: 4, fragments: 7.6}], ['boomr', {size: 0.25}],
            ['bouncr', {count: 3.4}], ['glitchr', {pitch: 0.25}]
        ].map(([name, params]) => [name + '_partial', name[0].toUpperCase() + name.slice(1), params]),
        ['jinglr_bad_values', 'Jinglr', {seed: 'x', instrumentSeed: 7.6, noteCount: 'x', phrase: 5}],
        ['transfxr_partial_noise', 'Transfxr', {noise}],
        ['mixr_generators', 'Mixr', {sources: JSON.stringify([
            {synth: 'Birdr', generator: '*', selectedGenerator: 'generate_crow', params: {pitch: 7}, renderSeed: -1},
            {synth: 'Clonkr', name: 7, generator: 'generate_none', selectedGenerator: 'generate_crow', params: {unknown: 1}, renderSeed: 'x'},
            {synth: 'Birdr', name: 'Third', params: {}}])}],
        ['mixr_unknown_generator', 'Mixr', {sources: JSON.stringify([null,
            {synth: 'Birdr', name: 'x'.repeat(70), generator: '*', selectedGenerator: 'generate_none'}])}],
        ['mixr_unreadable_sources', 'Mixr', {balance: 0.25, sources: '[{'}],
        ['mixr_unknown_source', 'Mixr', {masterVolume: 0.5, seed: 0.25, balance: 0.75, sources: JSON.stringify([
            {synth: 'Chattr', name: 'Gone', params: {}},
            {synth: 'Fractr', name: 'Old', params: without(snapshot('Fractr'), ['shards', 'stress', 'fracture']), renderSeed: 2}])}],
        ['birdr_bad_values', 'Birdr', {duration: 99, pitch: 'high', syllables: 3.4, voice: 9, unknown: 1}],
        ['bfxr_partial_unknown_key', 'Bfxr', {waveType: 2, frequency_start: 7, unknown: 1}],
        ['retired_synth', 'Stackr', {masterVolume: 0.5}]
    ];
    return cases.map(([file, synth, params]) => [file, sound_text(synth, '1.0.0', 'Old sound #1', params)]);
}

function collection_texts(page) {
    page.restart(1);
    const SaveLoad = page.names.SaveLoad;
    const birdr = page.tab('Birdr');
    birdr.set_active_tab();
    page.seed(2);
    for (const template of ['generate_crow', 'generate_crow', 'mutate_params']) birdr.template_clicked(template);
    birdr.synth.set_param('pitch', 0.25);
    birdr.parameter_changed();
    birdr.synth.set_locked_param('pitch', true);
    birdr.play_on_change = false;
    page.tab('Bfxr').create_new_sound = false;
    const current = SaveLoad.serialize_collection();
    const sounds = Object.fromEntries(old_sound_texts(page).map(([file, text]) => [file, JSON.stringify(JSON.parse(text).params)]));
    const record = (texts, selected) => ({files: texts.map(([name, text]) => [name, text, text]), selected_file_index: selected});
    const old = {
        Transfxr: {...record([['Old1', sounds.transfxr_noise], ['Old2', sounds.transfxr_noise_no_morph_target]], 1),
            create_new_sound: true, play_on_change: false, locked_params: {masterVolume: true, noise: true}},
        Fractr: {...record([['Rubble', sounds.fractr_no_stress]], 0), create_new_sound: false, play_on_change: true},
        Jinglr: record([['Tune', sounds.jinglr_no_instrument_seed]], 0),
        Zappr: {files: [], selected_file_index: -1, create_new_sound: true, play_on_change: true, locked_params: {}},
        Stackr: {...record([['Stack', sounds.retired_synth]], 0), create_new_sound: true, play_on_change: true, locked_params: {}},
        active_tab_index: 7
    };
    const renamed = {Pluckr: {...record([['String', sounds.pluckr_gravity]], 0), create_new_sound: true, play_on_change: true, locked_params: {}},
        active_tab_name: 'Stackr', active_tab_index: 3};
    return [['collection_current', current], ['collection_old', JSON.stringify(old)], ['collection_retired_active_tab', JSON.stringify(renamed)]];
}

function to_fixed_fixtures() {
    const random = mulberry32(1);
    const values = [0, -0, 0.04, -0.04, 0.05, 0.15, 0.25, 0.35, 0.75, 0.95, 1.05, 1.25, -1.25, 1.45, 2.5, 9.95, 9.96875, 99.95, 1000.25, 15.999,
        0.5, 1.5, 1e20, 1e21, 123456789.25, 5e-324, NaN, Infinity, ...Array.from({length: 40}, () => random() * 16),
        ...Array.from({length: 40}, () => Math.round(random() * 640) / 40)];
    return values.flatMap(value => [0, 1, 2].map(digits => ({value: to_hex_float(value), digits, text: value.toFixed(digits)})));
}

function silhouette_fixtures(page) {
    const random = page.names.SoundDSP.rng(0.25);
    const arrays = {
        one_sample: [[0.5], 10],
        shorter_than_height: [[0, 0.5, -0.25, 0.125, 0], 10],
        quiet: [Array(50).fill(0.001), 10],
        noise: [Array.from({length: 450}, (entry, i) => (random() * 2 - 1) * Math.sin(i / 143)), 200]
    };
    return Object.entries(arrays).map(([name, [values, height]]) => {
        const synth = page.make_synth('Birdr');
        const samples = Float32Array.from(values);
        synth.sound = page.names.RealizedSound.from_buffer(samples);
        return {name, height, samples: hex_list(samples), silhouette: hex_list(synth.generateSilhouette(height))};
    });
}

function random_fixtures(page) {
    const draw = random => hex_list(Array.from({length: 8}, () => random()));
    const from_seed = [0, 0.1, 0.25, 0.5, 50000 / 99999, 0.75, 1].map(seed =>
        ({seed: to_hex_float(seed), state: Math.floor(seed * 4294967295) >>> 0, values: draw(page.names.SoundDSP.rng(seed))}));
    const from_state = [0, 1, 2, 5, 0xffffffff].map(state => {
        page.seed(state);
        return {state, values: draw(page.math.random)};
    });
    return {from_seed, from_state};
}

function puredata_fixtures(page) {
    const count = 64;
    const random = page.names.SoundDSP.rng(0.6);
    const signal = (low, high) => Float32Array.from({length: count}, () => low + random() * (high - low));
    const signals = {audio: signal(-1, 1), other: signal(0.1, 2), third: signal(-0.5, 0.5), low: Float32Array.from({length: count}, () => -0.3),
        frequency: signal(-100, 6000), q: signal(-0.5, 8)};
    const calls = [['pd_mul', 'audio', 'other'], ['pd_div', 'audio', 'other'], ['pd_add', 'audio', 'other'], ['pd_polyadd', 'audio', 'other', 'third'],
        ['pd_clip', 'audio', 'low', 'other'], ['pd_sqrt', 'audio'], ['pd_osc', 'frequency'], ['pd_bp', 'audio', 'frequency', 'q'],
        ['pd_lop', 'audio', 'frequency'], ['pd_hip', 'audio', 'frequency'], ['pd_vcf', 'audio', 'frequency', 'q'], ['pd_c', 0.3], ['pd_noise']];
    page.run(`pd_set_stream_length_seconds(${count}.5 / SAMPLE_RATE)`);
    const operators = calls.map(([name, ...args]) => {
        page.seed(1);
        const output = page.run(name)(...args.map(arg => (typeof arg === 'string') ? signals[arg] : arg));
        return {name, args: args.map(arg => (typeof arg === 'string') ? arg : to_hex_float(arg)), output: hex_list(output)};
    });
    return {seed: 1, stream_length: count,
        signals: Object.fromEntries(Object.entries(signals).map(([name, values]) => [name, hex_list(values)])), operators,
        compiled: Object.fromEntries(Object.entries(page.names.puredata_functions).map(([name, compiled]) =>
            [name, compiled.toString().split('\n').filter(line => /^(const|return)/.test(line))]))};
}

function write_files(page, commit) {
    const files = {};
    const sounds = [];
    const collections = [];
    page.restart(1);
    for (const name of page.synth_names()) files[`files/${name}.bfxr`] = page.tab(name).serialize_params();
    for (const [name, text] of old_sound_texts(page)) files[`files/old_${name}.bfxr`] = text;
    for (const [name, text] of collection_texts(page)) files[`files/${name}.bcol`] = text;
    // The start state of seed 9 is the page every fixture is opened in; an old sound also finds no value that its migration sets.
    for (const [file, text] of Object.entries(files)) {
        page.restart(9);
        const tab = file.startsWith('files/old_') && Array.from(page.names.tabs).find(entry => entry.name === JSON.parse(text).synth_type);
        if (tab) leave_migrated_values(tab.synth);
        (file.endsWith('.bcol') ? collections : sounds).push({file: file.slice(6), ...load_text(page, text, file.endsWith('.bcol'))});
    }
    const header = {source_commit: commit};
    files['files/sounds.json'] = format_json({...header, sounds}) + '\n';
    files['files/collections.json'] = format_json({...header, collections}) + '\n';
    files['files/silhouette.json'] = format_json({...header, silhouettes: silhouette_fixtures(page)}) + '\n';
    files['files/random.json'] = format_json({...header, ...random_fixtures(page)}) + '\n';
    files['files/to_fixed.json'] = format_json({...header, values: to_fixed_fixtures()}) + '\n';
    files['files/puredata.json'] = format_json({...header, ...puredata_fixtures(page)}) + '\n';
    files['files/template_bounds.json'] = format_json({...header, templates: page.names.TEMPLATES_JSON}) + '\n';
    return files;
}

// ---- Commands ----

function main() {
    const request = JSON.parse(process.argv[2]);
    const page = new Page(request.clone);
    if (request.command === 'buffer') {
        const ids = request.cases.flatMap(id => id.includes('/') ? [id]
            : JSON.parse(fs.readFileSync(path.join(request.golden_dir, 'cases', id + '.json'), 'utf8')).cases.map(entry => id + '/' + entry.id));
        for (const id of ids) process.stdout.write(buffer_record(page, request.golden_dir, id));
        return;
    }
    const log = [];
    let files = {};
    if (request.command === 'definitions') files = write_definitions(page, request.commit);
    if (request.command === 'cases') files = write_cases(page, request.commit, request.synth, log);
    if (request.command === 'files') files = write_files(page, request.commit);
    if (request.command === 'load') {
        page.restart(9);
        files['load'] = format_json(load_text(page, fs.readFileSync(request.file, 'utf8'), request.file.endsWith('.bcol'))) + '\n';
    }
    log.push(...new Set(page.errors));
    process.stdout.write(JSON.stringify({files, log}));
}

main();
