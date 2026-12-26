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

def make_figure(name, caption, pictures):
    data, (width, height) = pictures[name]
    shown = re.sub(r"\*\*(.+?)\*\*", r"<b>\1</b>", html.escape(caption))
    shown = re.sub(r"&lt;(/?kbd)&gt;", r"<\1>", shown)
    plain = html.escape(re.sub(r"\*\*|</?kbd>", "", caption), quote=True)
    size  = "wide" if width > 1000 else ("narrow" if width < 500 else "")
    return (f'<figure class="{size}"><img width="{width}" height="{height}" alt="{plain}" src="data:{get_media_type(data)};base64,{base64.b64encode(data).decode("ascii")}">'
            f"<figcaption>{shown}</figcaption></figure>")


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
figure { margin: 1.75rem auto; text-align: center; }
figure img { display: block; margin: 0 auto; max-width: 100%; height: auto; border-radius: .25rem; }
figure.wide { width: min(100vw - 2rem, 76rem); margin-left: 50%; transform: translateX(-50%); }
figure.exact, figure.full { width: auto; margin-left: 0; margin-right: 0; transform: none; }
figure.exact img, figure.full img { max-width: none; image-rendering: pixelated; }
figure.full { overflow-x: auto; }
figure.shrunk img { cursor: zoom-in; }
figure.full img { cursor: zoom-out; }
@media print { figure { width: auto !important; margin-left: 0 !important; transform: none !important; } figure img { width: auto !important; height: auto !important; max-width: 100% !important; margin: 0 auto !important; } }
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

# Shows a pixel of a picture as one pixel of the screen, or as a square of them on a dense screen, so that the browser does
# not resample it. A picture that does not fit is shrunk by the style, and a click shows it in full ("The manual" of doc/editor/editor.md).
SCRIPT = """
"use strict";
const MIN_SCALE = 0.6; // CSS pixels per picture pixel: text gets too small below
const figures = Array.from(document.querySelectorAll("figure"), figure => ({figure, image: figure.querySelector("img"), full: false}));

function fit(entry) {
  const {figure, image} = entry;
  const ratio  = window.devicePixelRatio;
  const page   = document.documentElement.clientWidth;
  const margin = parseFloat(getComputedStyle(document.documentElement).fontSize);
  const width  = image.getAttribute("width");
  const height = image.getAttribute("height");
  const most   = Math.max(1, Math.round(ratio));
  let scale = most;
  while (scale > 0 && (width * scale / ratio > page - 2 * margin || scale / ratio < MIN_SCALE)) {
    --scale;
  }
  figure.classList.remove("exact", "full", "shrunk");
  figure.removeAttribute("style");
  image.removeAttribute("style");
  if (scale === 0 && !entry.full) {
    figure.classList.add("shrunk");
    return;
  }
  entry.full = scale === 0;
  figure.classList.add(entry.full ? "full" : "exact");
  scale = scale || most;
  image.style.width  = `${width * scale / ratio}px`;
  image.style.height = `${height * scale / ratio}px`;
  // The left edge is on a pixel of the screen
  const left  = figure.getBoundingClientRect().left + window.scrollX;
  const place = entry.full ? margin : (page - width * scale / ratio) / 2;
  const shift = Math.round(place * ratio) / ratio - left;
  if (entry.full) {
    figure.style.marginLeft = `${shift}px`;
    figure.style.width      = `${page - 2 * margin}px`;
    image.style.margin      = "0";
  } else {
    image.style.marginLeft = `${shift}px`;
  }
}

for (const entry of figures) {
  fit(entry);
  entry.image.addEventListener("click", () => { entry.full = !entry.full; fit(entry); });
}
window.addEventListener("resize", () => figures.forEach(fit)); // also at a change of the zoom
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


def convert(text, version_line, pictures, tables, work):
    """The Markdown as one HTML file, titled by its first heading. version_line is what the program prints with --version."""
    version = version_line.split()[1]
    text  = re.sub(r"^Stability: .*\n", "", text, flags=re.MULTILINE)
    title = re.search(r"^# (.*)$", text, re.MULTILINE)[1]
    text  = text.replace("<!-- version -->", f" {version}")
    text  = re.sub(r"<!-- keys: .*? -->", "", text)
    text  = re.sub(r"<!-- table: ([\w-]+) -->.*?<!-- end of table -->", r"<!--table \1-->", text, flags=re.DOTALL)
    captions = {}

    def take_caption(match):
        captions[match[1]] = " ".join(match[2].split())
        return f"<!--picture {match[1]}-->"
    text = re.sub(r"<!-- picture: ([\w-]+): (.*?) -->", take_caption, text, flags=re.DOTALL)
    text = re.sub(r"<!-- .*?-->\n?", "", text, flags=re.DOTALL) # for who edits the text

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


def check_pandoc():
    if not shutil.which("pandoc"):
        raise Manual_error("pandoc is missing: install it (https://pandoc.org), on Ubuntu with 'apt install pandoc'")


def write_manual(text, source, output, version_line, pictures, tables, names, keys, work, modifiers=frozenset(), unlisted=frozenset(), max_size=None):
    """Checks the text of the file source against what the program has shown and writes the HTML file, of at most max_size bytes."""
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
