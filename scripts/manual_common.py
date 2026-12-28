"""The part of a program's manual that is the same for every program: the Markdown of its text as one HTML file with its
pictures inside, and the checks of the text against what the program has shown.

A script of a program collects the facts, takes the pictures and makes the tables, then calls write_manual().
"""
import base64
import difflib
import html
import io
import re
import shutil
import subprocess
from pathlib import Path

from PIL import Image, ImageChops, ImageFilter

ROOT       = Path(__file__).resolve().parent.parent
MAX_COLORS = 256   # of a picture
WIKI_WIDTH = 896   # pixels of the column of a page of the GitHub wiki, which shrinks a wider picture

# When a picture counts as one with bands (has_bands())
BAND_BLOCK     = 8     # pixels of an area
MAX_BAND_STEP  = 1     # of 255, between the mean brightness of an area
MAX_BAND_SHARE = 0.002 # of the smooth areas
MAX_SMOOTH_DETAIL = 3  # of 255, from a pixel to those around it in a smooth area


class Manual_error(Exception):
    pass


# ------------------------------------------------------------------------------------------------------------------------
# Pictures
# ------------------------------------------------------------------------------------------------------------------------

def encode_picture(image):
    """An RGB image as (PNG file as bytes, size), which is what a picture of the manual is."""
    stream = io.BytesIO()
    image.quantize(MAX_COLORS, dither=Image.Dither.NONE).save(stream, "PNG", optimize=True)
    return stream.getvalue(), image.size


def has_bands(image, shown):
    """Whether the smooth areas of an RGB image have steps when it is shown as the second one: their mean brightness is
    another one then. Text and edges do not count."""
    size    = (max(1, image.width // BAND_BLOCK), max(1, image.height // BAND_BLOCK))
    grays   = [picture.convert("L") for picture in (image, shown)]
    means   = [gray.resize(size, Image.Resampling.BOX) for gray in grays]
    errors  = ImageChops.difference(*means).tobytes()
    details = ImageChops.difference(grays[0], grays[0].filter(ImageFilter.BoxBlur(BAND_BLOCK // 2))).filter(ImageFilter.MaxFilter(BAND_BLOCK + 1)).resize(size, Image.Resampling.NEAREST).tobytes()
    smooth  = [error for error, detail in zip(errors, details) if detail <= MAX_SMOOTH_DETAIL]
    return sum(1 for error in smooth if error > MAX_BAND_STEP) > len(smooth) * MAX_BAND_SHARE


def encode_rendered_picture(image):
    """As encode_picture(), for an image with a rendered scene: the smallest form that shows no bands."""
    forms = [encode_picture(image)[0]]
    for options in ({"format": "WEBP", "quality": 90, "method": 6}, {"format": "PNG", "optimize": True}):
        stream = io.BytesIO()
        image.save(stream, **options)
        forms.append(stream.getvalue())
    for data in sorted(forms, key=len):
        with Image.open(io.BytesIO(data)) as shown:
            if not has_bands(image, shown.convert("RGB")):
                return data, image.size
    raise Manual_error("no form of a picture is without bands") # the last form has every color


def get_media_type(data):
    return "image/webp" if data[:4] == b"RIFF" else "image/png"


# ------------------------------------------------------------------------------------------------------------------------
# The checks of the text
# ------------------------------------------------------------------------------------------------------------------------

def get_line(text, position):
    return text.count("\n", 0, position) + 1


def check_names(text, names, errors):
    """What is bold names a window or an item of the program, and a > goes from a menu to its item."""
    known = names | {re.sub(r" \(.*\)$", "", name) for name in names} # "Name (2)" may be written as "Name"
    for match in re.finditer(r"\*\*(.+?)\*\*", text, re.DOTALL):
        for name in re.split(r"\s+>\s+", " ".join(match[1].split())):
            if name not in known:
                close = difflib.get_close_matches(name, sorted(known), 1)
                errors.append(f"line {get_line(text, match.start())}: the program shows no window, button or menu item '{name}'" + (f"; there is '{close[0]}'" if close else ""))


def check_keys(text, keys, errors, modifiers=frozenset(), unlisted=frozenset()):
    """Keys are <kbd>; a row of the key table names its commands in a comment.

    keys: the key names of each command, as the text writes them; modifiers: names that no command has;
    unlisted: commands that need no row.
    """
    known = {name for command_names in keys.values() for name in command_names} | set(modifiers)
    for match in re.finditer(r"<kbd>(.*?)</kbd>", text):
        if match[1] not in known:
            errors.append(f"line {get_line(text, match.start())}: the program has no use for the key {match[1]}")
    told = set()
    for match in re.finditer(r"^.*<!-- keys: (.*?) -->.*$", text, re.MULTILINE):
        commands = match[1].split()
        line     = get_line(text, match.start())
        unknown  = [command for command in commands if command not in keys]
        if unknown:
            errors.append(f"line {line}: the program has no key for {', '.join(unknown)}")
            continue
        told.update(commands)
        wanted  = sorted(name for command in commands for name in keys[command])
        written = sorted(re.findall(r"<kbd>(.*?)</kbd>", match[0].split("<!-- keys:")[0]))
        if written != wanted:
            errors.append(f"line {line}: the keys of {match[1]} are {', '.join(wanted)}, and the text has {', '.join(written)}")
    missing = set(keys) - told - set(unlisted)
    if missing:
        errors.append(f"the key table has no row for {', '.join(sorted(missing))}")


def check_markers(text, pictures, tables, errors):
    for kind, wanted in (("picture", set(pictures)), ("table", set(tables))):
        used = re.findall(rf"<!-- {kind}: ([\w-]+)", text)
        errors.extend(f"there is no {kind} {name}" for name in sorted(set(used) - wanted))
        errors.extend(f"the text has no place for the {kind} {name}" for name in sorted(wanted - set(used)))
        errors.extend(f"the {kind} {name} is there twice" for name in sorted({name for name in used if used.count(name) > 1}))


# ------------------------------------------------------------------------------------------------------------------------
# The page
# ------------------------------------------------------------------------------------------------------------------------

def make_caption(caption):
    """The caption of a picture as (HTML, plain text for an attribute)."""
    shown = re.sub(r"\*\*(.+?)\*\*", r"<b>\1</b>", html.escape(caption))
    shown = re.sub(r"&lt;(/?kbd)&gt;", r"<\1>", shown)
    return shown, html.escape(re.sub(r"\*\*|</?kbd>", "", caption), quote=True)


def get_forms(picture):
    """The forms of a picture as (devicePixelRatio, PNG or WebP file as bytes, size), from the smallest ratio on. A picture
    is such a list, whose first ratio is 1, or one form alone as (file, size)."""
    return picture if isinstance(picture, list) else [(1, *picture)]


def make_figure(name, caption, pictures):
    shown, plain = make_caption(caption)
    images = []
    for index, (ratio, data, (width, height)) in enumerate(get_forms(pictures[name])):
        source = f'data:{get_media_type(data)};base64,{base64.b64encode(data).decode("ascii")}'
        # The script shows the form for the screen; without it there is the first one
        images.append(f'<img data-ratio="{ratio}" width="{width}" height="{height}" alt="{plain}" {"data-src" if index else "src"}="{source}"{" hidden" if index else ""}>')
    return f"<figure>{''.join(images)}<figcaption>{shown}</figcaption></figure>"


STYLE = """
:root { color-scheme: light dark; --text: #1d2125; --back: #fbfaf7; --soft: #5d666f; --line: #d9d6cd; --shade: #f0eee7; --link: #1a5fa8; }
@media (prefers-color-scheme: dark) { :root { --text: #dcdfe2; --back: #17191b; --soft: #9aa3ab; --line: #383d42; --shade: #22262a; --link: #7db4ee; } }
* { box-sizing: border-box; }
html { -webkit-text-size-adjust: 100%; scroll-behavior: smooth; }
body { margin: 0; padding: 0 1rem 4rem; background: var(--back); color: var(--text); font: 1.0625rem/1.6 system-ui, sans-serif; overflow-wrap: break-word; }
main { max-width: 44rem; margin: 0 auto; }
h1 { font-size: 2.2rem; line-height: 1.2; margin: 2.5rem 0 1rem; }
h2 { font-size: 1.6rem; line-height: 1.25; margin: 3.5rem 0 1rem; padding-top: 1rem; border-top: 1px solid var(--line); }
h3 { font-size: 1.2rem; margin: 2rem 0 .5rem; }
a { color: var(--link); }
nav { margin: 2rem 0; background: var(--shade); border-radius: .5rem; padding: 1rem 1.25rem; font-size: .95rem; }
nav > p { margin: 0 0 .5rem; font-weight: 600; }
nav ul { margin: 0; padding-left: 1.1rem; }
nav > ul { columns: 19rem; column-gap: 2rem; padding-left: 0; list-style: none; }
nav > ul > li { break-inside: avoid; margin-bottom: .5rem; }
nav li li { color: var(--soft); }
figure { margin: 1.75rem calc(50% - 50vw + 1rem); text-align: center; }
figure img[hidden] { display: none; }
figure img:not([hidden]) { display: block; margin: 0 auto; max-width: 100%; height: auto; border-radius: .25rem; }
figure.exact img, figure.full img { image-rendering: pixelated; }
figure.full { overflow-x: auto; }
figure.full img { max-width: none; cursor: zoom-out; }
figure.reduced img { cursor: zoom-in; }
figure.reduced figcaption::after { content: " (Reduced to fit the window: click the picture for its full size.)"; }
@media print { figure { margin-left: 0 !important; margin-right: 0 !important; } figure img { width: auto !important; height: auto !important; max-width: 100% !important; image-rendering: auto !important; } figure figcaption::after { content: none !important; } }
@media (max-width: 30rem) { figure { margin-left: -1rem; margin-right: -1rem; } figcaption { padding: 0 1rem; } }
figcaption { max-width: 44rem; margin: .5rem auto 0; color: var(--soft); font-size: .9rem; }
kbd { border: 1px solid var(--line); border-bottom-width: 2px; border-radius: .25rem; background: var(--shade); padding: .05em .4em; font: .85em system-ui, sans-serif; white-space: nowrap; }
code { background: var(--shade); border-radius: .2rem; padding: .1em .3em; font-size: .9em; }
.table, main > table { display: block; overflow-x: auto; margin: 1.5rem 0; max-width: 100%; }
table { border-collapse: collapse; font-size: .9rem; line-height: 1.35; }
.table { width: min(100vw - 2rem, 76rem); max-width: none; margin-left: 50%; transform: translateX(-50%); }
.table table { margin: 0 auto; }
th, td { text-align: left; vertical-align: top; padding: .4rem .6rem; border-bottom: 1px solid var(--line); }
thead th { vertical-align: bottom; }
.table td { white-space: nowrap; }
.table.words td { white-space: normal; }
.table tbody th { position: sticky; left: 0; background: var(--back); white-space: nowrap; font-weight: 500; }
img.icon { width: 1.75rem; height: 1.5rem; vertical-align: middle; }
"""

# A picture is shown in the form for the screen, at a whole number of screen pixels per picture pixel ("The manual" of doc/editor/editor.md).
SCRIPT = """
"use strict";
const SLACK = 0.004; // of a screen pixel: the browser cuts a length to 1/64 or 1/60 pixel, and the size stays whole
const figures = Array.from(document.querySelectorAll("figure"), figure => ({figure, images: Array.from(figure.querySelectorAll("img")), full: false}));

function choose(images, ratio) { // the form of the largest ratio that the screen has
  const chosen = images.filter(image => Number(image.dataset.ratio) <= ratio).pop() || images[0];
  if (chosen.dataset.src) {
    chosen.src = chosen.dataset.src;
    delete chosen.dataset.src;
  }
  for (const image of images) {
    image.hidden = image !== chosen;
  }
  return chosen;
}

function fit() {
  const ratio  = window.devicePixelRatio;
  const rooms  = figures.map(entry => entry.figure.clientWidth);
  figures.forEach((entry, index) => {
    const {figure, images} = entry;
    const image  = choose(images, ratio);
    const blocks = Math.max(1, Math.floor(ratio / Number(image.dataset.ratio))); // screen pixels per picture pixel
    const width  = (image.getAttribute("width")  * blocks + SLACK) / ratio;
    const height = (image.getAttribute("height") * blocks + SLACK) / ratio;
    const fits   = width <= rooms[index];
    const whole  = fits || entry.full;
    figure.classList.toggle("exact", fits);
    figure.classList.toggle("full", !fits && entry.full);
    figure.classList.toggle("reduced", !whole);
    image.style.width  = whole ? `${width}px`  : "";
    image.style.height = whole ? `${height}px` : "";
  });
}

function watch() { // the ratio changes with the zoom, the text size of the system and the monitor
  window.matchMedia(`(resolution: ${window.devicePixelRatio}dppx)`).addEventListener("change", () => { fit(); watch(); }, {once: true});
}

for (const entry of figures) {
  for (const image of entry.images) {
    image.addEventListener("click", () => { entry.full = !entry.full; fit(); });
  }
}
window.addEventListener("resize", fit);
fit();
watch();
"""

TEMPLATE = """<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<meta name="generator" content="%VERSION_LINE%">
<title>$pagetitle$</title>
<style>%STYLE%</style>
</head>
<body>
$toc$
<main>
$body$
</main>
<script>%SCRIPT%</script>
</body>
</html>
"""


def move_contents(page):
    """The table of contents goes behind the introduction, without the title of the manual."""
    toc = re.search(r"<body>\n<ul>\n<li><a [^>]*>[^<]*</a>\n?(<ul>.*</ul>)</li>\n</ul>\n<main>", page, re.DOTALL)
    if toc is None:
        raise Manual_error("pandoc has made another table of contents than this script knows")
    page = page.replace(toc[0], "<body>\n<main>")
    return page.replace("<h2", f'<nav aria-label="Contents"><p>Contents</p>\n{toc[1]}\n</nav>\n<h2', 1)


def resolve_markers(text, version_line):
    """The Markdown with its comments gone but for <!--table NAME--> and <!--picture NAME-->, and the captions by picture."""
    text = re.sub(r"^Stability: .*\n", "", text, flags=re.MULTILINE)
    text = text.replace("<!-- version -->", f" {version_line.split()[1]}")
    text  = re.sub(r"<!-- keys: .*? -->", "", text)
    text  = re.sub(r"<!-- table: ([\w-]+) -->.*?<!-- end of table -->", r"<!--table \1-->", text, flags=re.DOTALL)
    captions = {}

    def take_caption(match):
        captions[match[1]] = " ".join(match[2].split())
        return f"<!--picture {match[1]}-->"
    text = re.sub(r"<!-- picture: ([\w-]+): (.*?) -->", take_caption, text, flags=re.DOTALL)
    return re.sub(r"<!-- .*?-->\n?", "", text, flags=re.DOTALL), captions # the others are for who edits the text


def convert(text, version_line, pictures, tables, work):
    """The Markdown as one HTML file, titled by its first heading. version_line is what the program prints with --version."""
    text, captions = resolve_markers(text, version_line)
    title = re.search(r"^# (.*)$", text, re.MULTILINE)[1]
    template = work / "template.html"
    template.write_text(TEMPLATE.replace("%VERSION_LINE%", version_line).replace("%STYLE%", STYLE.replace("$", "$$")).replace("%SCRIPT%", SCRIPT.replace("$", "$$")), encoding="utf-8")
    command = ["pandoc", "--from=gfm", "--to=html5", "--standalone", "--toc", "--toc-depth=3", "--wrap=none", "--metadata", f"pagetitle={title}", f"--template={template}"]
    result  = subprocess.run(command, input=text.encode("utf-8"), capture_output=True)
    if result.returncode != 0:
        raise Manual_error(f"pandoc: {result.stderr.decode('utf-8', errors='replace')}")
    page = result.stdout.decode("utf-8").replace("\r\n", "\n")
    page = move_contents(page)
    page = re.sub(r"<!--table ([\w-]+)-->", lambda match: tables[match[1]](), page)
    page = re.sub(r"<!--picture ([\w-]+)-->", lambda match: make_figure(match[1], captions[match[1]], pictures), page)
    ids     = set(re.findall(r'\bid="([^"]+)"', page))
    missing = sorted(set(re.findall(r'href="#([^"]+)"', page)) - ids)
    if missing:
        raise Manual_error(f"links lead to no heading: {', '.join(missing)}")
    if "<!--" in page or re.search(r'(?:src|href)="(?!data:|#|https://)', page):
        raise Manual_error("a marker or a link to another file is left in the page")
    return page


def get_github_ids(text):
    """The ids that GitHub gives to the headings of a Markdown text."""
    ids = []
    for heading in re.findall(r"^#{1,6} (.*)$", text, re.MULTILINE):
        name  = re.sub(r"[^\w\- ]", "", re.sub(r"<[^>]*>", "", heading).strip().lower()).replace(" ", "-")
        count = sum(1 for used in ids if re.fullmatch(rf"{re.escape(name)}(-\d+)?", used))
        ids.append(f"{name}-{count}" if count else name)
    return set(ids)


def write_wiki(text, page_name, version_line, pictures, tables, directory, is_paired):
    """Writes the manual into a clone of the GitHub wiki: <page_name>.md and its pictures in images/<page_name in lower case>/.
    is_paired: each picture has a form for a devicePixelRatio of 1 and one for 2. Pictures there that the manual no longer
    has are removed. Commit and push are for who runs the script."""
    if not (directory / ".git").exists():
        raise Manual_error(f"{directory} is no clone of the wiki")
    text, captions = resolve_markers(text, version_line)
    missing = sorted(set(re.findall(r"\]\(#([^)]+)\)", text)) - get_github_ids(text))
    if missing:
        raise Manual_error(f"links lead to no heading on GitHub: {', '.join(missing)}")
    place = f"images/{page_name.lower()}"
    files = {}

    def make_wiki_figure(match):
        name          = match[1]
        forms         = get_forms(pictures[name])
        shown, plain  = make_caption(captions[name])
        width         = forms[0][2][0]
        sources       = []
        if is_paired and (width > WIKI_WIDTH or [(ratio, size[0]) for ratio, _, size in forms] != [(1, width), (2, 2 * width)]):
            raise Manual_error(f"the picture {name} is no pair for the wiki, at most {WIKI_WIDTH} pixels wide and twice that: {', '.join(str(size[0]) for _, _, size in forms)} pixels")
        for ratio, data, _ in forms if is_paired else forms[:1]:
            file = f"{name}{f'-{ratio}x' if ratio > 1 else ''}.{'webp' if get_media_type(data) == 'image/webp' else 'png'}"
            files[file] = data
            sources.append(f"{place}/{file}")
        image = f'<img src="{sources[0]}" width="{width}" alt="{plain}">'
        if is_paired: # GitHub removes "2x" from a srcset and keeps the media query
            image = f'<picture><source media="(min-resolution: 1.5dppx)" srcset="{sources[1]}">{image}</picture>'
        return f'<p align="center">{image}<br><sub>{shown}</sub></p>'

    def make_icon(match):
        file = f"icon-{re.sub(r'[^a-z0-9]+', '-', html.unescape(match[2]).lower()).strip('-')}.svg"
        files[file] = base64.b64decode(match[1])
        return f'<img src="{place}/{file}" width="28" height="24" alt=""> {match[2]}'

    def make_wiki_table(match):
        return re.sub(r'<img class="icon" src="data:image/svg\+xml;base64,([^"]+)" alt=""> ([^<]+)', make_icon, tables[match[1]]())
    text = re.sub(r"<!--table ([\w-]+)-->", make_wiki_table, text)
    text = re.sub(r"<!--picture ([\w-]+)-->", make_wiki_figure, text)
    if "<!--" in text or "data:" in text or re.search(r"\]\((?!#|https://)", text):
        raise Manual_error("a marker, a picture or a link to another file is left in the wiki page")
    images = directory / place
    images.mkdir(parents=True, exist_ok=True)
    for old in images.iterdir():
        if old.is_file() and old.name not in files:
            old.unlink()
    for file, data in files.items():
        (images / file).write_bytes(data)
    page = directory / f"{page_name}.md"
    page.write_text(text, encoding="utf-8", newline="\n")
    print(f"{page}  {len(files)} pictures in {images}, {sum(len(data) for data in files.values()) / (1024 * 1024):.1f} MiB")


def check_pandoc():
    if not shutil.which("pandoc"):
        raise Manual_error("pandoc is missing: install it (https://pandoc.org), on Ubuntu with 'apt install pandoc'")


def write_manual(text, source, output, version_line, pictures, tables, names, keys, work, modifiers=frozenset(), unlisted=frozenset(), max_size=None, wiki=None):
    """Checks the text of the file source against what the program has shown and writes the HTML file, of at most max_size bytes.
    wiki is (name of the page, directory of the clone, pictures of the wiki or None for those of the file) of write_wiki()."""
    errors = []
    check_markers(text, pictures, tables, errors)
    check_names(text, names, errors)
    check_keys(text, keys, errors, modifiers, unlisted)
    if errors:
        raise Manual_error(f"{source.relative_to(ROOT).as_posix()} does not fit the program:\n  " + "\n  ".join(errors))
    page   = convert(text, version_line, pictures, tables, work)
    data   = page.encode("utf-8")
    if max_size and len(data) > max_size:
        raise Manual_error(f"the manual has {len(data) / (1024 * 1024):.1f} MiB, more than the {max_size / (1024 * 1024):g} MiB that it may have")
    output = output.resolve()
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_bytes(data)
    print(f"{output}  {output.stat().st_size / (1024 * 1024):.1f} MiB, {len(pictures)} pictures")
    if wiki:
        write_wiki(text, wiki[0], version_line, wiki[2] or pictures, tables, wiki[1].resolve(), is_paired=wiki[2] is not None)
