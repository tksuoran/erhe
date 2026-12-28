#!/usr/bin/env python3
"""List every third-party dependency with its pin and the newest version of it.

Reads the pins from the repository and asks GitHub (through `gh`, so that a
login gives the higher rate limit), sqlite.org, the Google Maven repository,
services.gradle.org and PyPI. Changes nothing.

Usage:
    py -3 scripts/dependency_versions.py [--only <text>] [--outdated] [--fork-commits]

"newest" is the newest stable tag of the same form as the pinned one, or the
head of the branch when the pin is a commit. For a fork it is that of the
upstream repository, and the note says how the fork differs from it.

See .claude/skills/erhe-dependency-update/SKILL.md.
"""

import argparse
import concurrent.futures
import json
import re
import subprocess
import sys
import urllib.request
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[1]

# Packages whose pin follows a branch other than the default one; for a fork, the upstream branch it starts from.
BRANCHES = {"metal-cpp": "metal-cpp_27", "mimalloc": "main"}

# The newest vulkan-sdk-* tag that all of these have is the shared version.
VULKAN_SDK_GROUP = (
    "KhronosGroup/Vulkan-Headers",
    "zeux/volk",
    "KhronosGroup/SPIRV-Headers",
    "KhronosGroup/SPIRV-Tools",
    "KhronosGroup/glslang",
    "KhronosGroup/SPIRV-Cross",
    "KhronosGroup/Vulkan-ValidationLayers",
)

# Code copied into the repository: name, upstream, file, pattern of the version in it.
COPIED_CODE = (
    ("Dear ImGui",         "ocornut/imgui",                 "src/imgui/imgui/imgui.h",                       r'#define IMGUI_VERSION\s+"([^"]+)"'),
    ("miniaudio",          "mackron/miniaudio",             "src/miniaudio/miniaudio.h",                     r"miniaudio - v([0-9.]+)"),
    ("RapidJSON",          "Tencent/rapidjson",             "src/rapidjson/include/rapidjson/rapidjson.h",   r"RAPIDJSON_MAJOR_VERSION (\d+)\n#define RAPIDJSON_MINOR_VERSION (\d+)\n#define RAPIDJSON_PATCH_VERSION (\d+)"),
    ("robin-hood-hashing", "martinus/robin-hood-hashing",   "src/editor/robin_hood.h",                       r"ROBIN_HOOD_VERSION_MAJOR (\d+).*\n#define ROBIN_HOOD_VERSION_MINOR (\d+).*\n#define ROBIN_HOOD_VERSION_PATCH (\d+)"),
    ("FastNoiseLite",      "Auburn/FastNoiseLite",          "src/hextiles/FastNoiseLite.h",                  r"VERSION: ([0-9.]+)"),
    ("HIDAPI",             "libusb/hidapi",                 "src/hidapi/hidapi.h",                           r"HID_API_VERSION_MAJOR\s+(\d+)[\s\S]*?HID_API_VERSION_MINOR\s+(\d+)[\s\S]*?HID_API_VERSION_PATCH\s+(\d+)"),
    ("spng",               "randy408/libspng",              "src/spng/spng.h",                               r"SPNG_VERSION_MAJOR (\d+)\n#define SPNG_VERSION_MINOR (\d+)\n#define SPNG_VERSION_PATCH (\d+)"),
)

PRE_RELEASE = re.compile(r"(?i)(alpha|beta|preview|(^|[^a-z])(rc|pre|dev|wip|nightly)([^a-z]|$))")
COMMIT      = re.compile(r"^[0-9a-f]{40}$")


class Dependency:
    def __init__(self, name, place, pin, repository=None):
        self.name       = name
        self.place      = place
        self.pin        = pin
        self.repository = repository
        self.newest     = "?"
        self.state      = "?"
        self.note       = ""


def gh(*arguments):
    result = subprocess.run(["gh", "api", *arguments], capture_output=True, text=True, encoding="utf-8")
    if result.returncode != 0:
        raise RuntimeError("gh api {}: {}".format(arguments[0], result.stderr.strip()))
    return json.loads(result.stdout)


def fetch(url):
    request = urllib.request.Request(url, headers={"User-Agent": "dependency-versions"})
    with urllib.request.urlopen(request, timeout=30) as response:
        return response.read().decode("utf-8")


def read(path):
    return (REPO_ROOT / path).read_text(encoding="utf-8")


def numbers(version):
    return tuple(int(part) for part in re.findall(r"\d+", version))


def tag_form(tag):
    return re.sub(r"\d+([._-]\d+)*", "#", tag)


def newest_tag(tags, like):
    """Newest stable tag that differs from `like` in its numbers alone."""
    candidates = [tag for tag in tags if (tag_form(tag) == tag_form(like)) and not PRE_RELEASE.search(tag)]
    return max(candidates, key=numbers) if candidates else None


QUERY = """
query($owner: String!, $name: String!) {
  repository(owner: $owner, name: $name) {
    isFork
    parent { nameWithOwner }
    latestRelease { tagName }
    defaultBranchRef { name target { oid ... on Commit { committedDate } } }
    refs(refPrefix: "refs/tags/", first: 100, orderBy: {field: TAG_COMMIT_DATE, direction: DESC}) { nodes { name } }
  }
}
"""


class Repositories:
    """Each repository is asked once."""
    def __init__(self):
        self.answers = {}

    def get(self, repository):
        if repository not in self.answers:
            owner, name = repository.split("/")
            answer = gh("graphql", "-f", "query=" + QUERY, "-f", "owner=" + owner, "-f", "name=" + name)["data"]["repository"]
            self.answers[repository] = {
                "parent":  answer["parent"]["nameWithOwner"] if answer["isFork"] and answer["parent"] else None,
                "release": answer["latestRelease"]["tagName"] if answer["latestRelease"] else None,
                "branch":  answer["defaultBranchRef"]["name"],
                "head":    answer["defaultBranchRef"]["target"]["oid"],
                "date":    answer["defaultBranchRef"]["target"]["committedDate"][:10],
                "tags":    [node["name"] for node in answer["refs"]["nodes"]],
            }
        return self.answers[repository]


def strip_comments(text):
    return re.sub(r"(?m)(^|\s)#.*$", r"\1", text)


def cmake_packages():
    files = [REPO_ROOT / "CMakeLists.txt", *sorted((REPO_ROOT / "cmake").glob("*.cmake")), *sorted((REPO_ROOT / "src").rglob("CMakeLists.txt"))]
    packages = []
    for path in files:
        raw       = path.read_text(encoding="utf-8")
        text      = strip_comments(raw)
        variables = dict(re.findall(r'set\((\w+)\s+"?([^\s")]+)"?\)', text))
        place     = path.relative_to(REPO_ROOT).as_posix()
        for match in re.finditer(r"(?:CPMAddPackage|FetchContent_Declare)\(\s*([^)]*)\)", re.sub(r"\$\{(\w+)\}", lambda m: variables.get(m.group(1), m.group(0)), text)):
            body   = match.group(1)
            fields = dict(re.findall(r"\b(NAME|VERSION|GIT_TAG|GITHUB_REPOSITORY|GIT_REPOSITORY|URL)\s+(\S+)", body))
            name   = fields.get("NAME", body.split()[0])
            line   = next((i for i, l in enumerate(raw.splitlines(), 1) if re.match(r"\s*(NAME\s+)?" + re.escape(name) + r"\s*$", l)), 0)
            repository = fields.get("GITHUB_REPOSITORY")
            pin        = fields.get("GIT_TAG", "v" + fields["VERSION"] if "VERSION" in fields else None)
            address    = fields.get("GIT_REPOSITORY", fields.get("URL", ""))
            github     = re.match(r"https://github\.com/([^/]+/[^/]+?)(?:\.git)?(?:$|/(?:archive|releases/download)/([^/]+?)(?:\.tar\.gz)?(?:$|/))", address)
            if github:
                repository = github.group(1)
                pin        = github.group(2) or pin
            packages.append(Dependency(name, "{}:{}".format(place, line), pin, repository))
    unique = {}
    for package in packages:
        unique.setdefault((package.name, package.pin), package)
    return list(unique.values())


def resolve_fork(dependency, repositories, upstream_name, with_commits):
    upstream = repositories.get(upstream_name)
    branch   = BRANCHES.get(dependency.name, upstream["branch"])
    compare  = gh("repos/{}/compare/{}...{}:{}".format(upstream_name, branch, dependency.repository.split("/")[0], dependency.pin))
    base     = compare["merge_base_commit"]
    dependency.newest = (newest_tag(upstream["tags"], "vulkan-sdk-0") if upstream_name in VULKAN_SDK_GROUP else None) or upstream["release"] or (newest_tag(upstream["tags"], upstream["tags"][0]) if upstream["tags"] else None) or upstream["head"][:10]
    dependency.state  = "fork"
    dependency.note   = "fork of {}: {} commits on {} ({}); {} has {} more".format(
        upstream_name, compare["ahead_by"], base["sha"][:10], base["commit"]["committer"]["date"][:10], branch, compare["behind_by"]
    )
    if with_commits:
        for commit in compare["commits"]:
            dependency.note += "\n        {} {}".format(commit["sha"][:10], commit["commit"]["message"].splitlines()[0])


def resolve_github(dependency, repositories, with_commits):
    answer = repositories.get(dependency.repository)
    if answer["parent"] and dependency.repository.startswith("tksuoran/"):
        resolve_fork(dependency, repositories, answer["parent"], with_commits)
        return
    if COMMIT.match(dependency.pin):
        branch = BRANCHES.get(dependency.name, answer["branch"])
        compare = gh("repos/{}/compare/{}...{}".format(dependency.repository, dependency.pin, branch))
        head    = compare["commits"][-1] if compare["commits"] else compare["base_commit"]
        dependency.newest = head["sha"]
        dependency.state  = "newest" if compare["ahead_by"] == 0 else "OUTDATED"
        dependency.note   = "{} is {} commits ahead ({}); newest release {}".format(
            branch, compare["ahead_by"], head["commit"]["committer"]["date"][:10], answer["release"] or "none"
        )
        return
    tags = answer["tags"]
    pin  = dependency.pin
    if (pin not in tags) and (pin.lstrip("v") in tags):
        pin = pin.lstrip("v")
    dependency.pin    = pin
    dependency.newest = newest_tag(tags, pin) or "?"
    dependency.state  = "OUTDATED" if numbers(dependency.newest) > numbers(pin) else "newest"
    if answer["release"] and (answer["release"] != dependency.newest):
        dependency.note = "GitHub names {} as the latest release".format(answer["release"])


def resolve_sqlite(dependency):
    dependency.pin = dependency.pin.lstrip("v")
    row = next(line for line in fetch("https://www.sqlite.org/download.html").splitlines() if re.match(r"PRODUCT,.*sqlite-amalgamation-", line))
    _, version, path, _, sha3 = row.split(",")
    dependency.newest = version
    dependency.state  = "newest" if version == dependency.pin else "OUTDATED"
    dependency.note   = "https://www.sqlite.org/{} SHA3_256={}".format(path, sha3)


def resolve_version(dependency, newest, note=""):
    dependency.newest = newest
    dependency.state  = "OUTDATED" if numbers(newest) > numbers(dependency.pin) else "newest"
    dependency.note   = note


def resolve_copy(dependency, repositories):
    answer = repositories.get(dependency.repository)
    like   = dependency.pin.split()[0]
    newest = max((tag for tag in answer["tags"] if re.fullmatch(r"[A-Za-z-]*\d+([._]\d+)*", tag) and not PRE_RELEASE.search(tag)), key=numbers, default="?")
    resolve_version(dependency, newest, "copied code" + ("" if like == dependency.pin else ", pinned between releases"))


def vcpkg(repositories):
    text       = read("cmake/vcpkg.cmake")
    commit     = re.search(r"_vcpkg_commit (\w+)", text).group(1)
    dependency = Dependency("vcpkg", "cmake/vcpkg.cmake", commit, "microsoft/vcpkg")
    head     = repositories.get("microsoft/vcpkg")["head"]
    ports    = [entry if isinstance(entry, str) else entry["name"] for entry in json.loads(read("vcpkg.json"))["dependencies"]]
    baseline = "https://raw.githubusercontent.com/microsoft/vcpkg/{}/versions/baseline.json"
    old      = json.loads(fetch(baseline.format(commit)))["default"]
    new      = json.loads(fetch(baseline.format(head)))["default"]
    changed  = any(old[port] != new[port] for port in ports)
    dependency.newest = head
    dependency.state  = "OUTDATED" if changed else "newest"
    dependency.note   = "the ports decide: " + ", ".join("{} {} -> {}".format(port, old[port]["baseline"], new[port]["baseline"]) for port in ports)
    return dependency


def tools(repositories):
    """Build tools: a function per entry that makes the dependency."""
    def cpm():
        dependency = Dependency("CPM.cmake", "cmake/CPM.cmake", re.search(r"CPM_DOWNLOAD_VERSION (\S+)\)", read("cmake/CPM.cmake")).group(1))
        resolve_version(dependency, repositories.get("cpm-cmake/CPM.cmake")["release"])
        return dependency

    def ndk():
        dependency = Dependency("Android NDK", "android-*/app/build.gradle, build.yml", re.search(r'ndkVersion\s*=\s*["\']([^"\']+)', read("android-project/app/build.gradle")).group(1))
        releases = [r for r in gh("repos/android/ndk/releases?per_page=30") if not r["prerelease"]]
        newest   = max(releases, key=lambda r: numbers(r["tag_name"]))
        dependency.newest = newest["tag_name"]
        dependency.state  = "OUTDATED" if numbers(newest["tag_name"])[0] > numbers(dependency.pin)[0] else "newest"
        dependency.note   = "major version compared"
        return dependency

    def gradle_plugin():
        dependency = Dependency("Android Gradle plugin", "android-*/build.gradle", re.search(r"com\.android\.tools\.build:gradle:([0-9.]+)", read("android-project/build.gradle")).group(1))
        versions   = re.findall(r"<version>([0-9.]+)</version>", fetch("https://dl.google.com/dl/android/maven2/com/android/tools/build/gradle/maven-metadata.xml"))
        resolve_version(dependency, max(versions, key=numbers), "comes with the SDL fork (doc/android.md)")
        return dependency

    def gradle():
        dependency = Dependency("Gradle", "android-project/gradle/wrapper", re.search(r"gradle-([0-9.]+)-", read("android-project/gradle/wrapper/gradle-wrapper.properties")).group(1))
        resolve_version(dependency, json.loads(fetch("https://services.gradle.org/versions/current"))["version"], "comes with the SDL fork (doc/android.md)")
        return dependency

    def validation_layer():
        dependency = Dependency("Vulkan validation layer", "android-project/app/build.gradle", "vulkan-sdk-" + re.search(r'validationLayerVersion = "([^"]+)"', read("android-project/app/build.gradle")).group(1))
        newest     = newest_tag(repositories.get("KhronosGroup/Vulkan-ValidationLayers")["tags"], dependency.pin)
        resolve_version(dependency, newest, "comes with the SDL fork (doc/android.md)")
        return dependency

    return [cpm, ndk, gradle_plugin, gradle, validation_layer]


def workflow_pins():
    actions = {}
    python  = {}
    for path in sorted((REPO_ROOT / ".github/workflows").glob("*.yml")):
        text = path.read_text(encoding="utf-8")
        for name, version, comment in re.findall(r"uses:\s*([\w.-]+/[\w.-]+)[\w./-]*@(\S+)(?:\s*#\s*(\S+))?", text):
            actions[name] = comment or version
        for name, version in re.findall(r"([A-Za-z0-9_-]+)==([0-9.]+)", text):
            python[name] = version
    return actions, python


def action(name, pin, repositories):
    dependency = Dependency(name, ".github/workflows", pin)
    newest     = repositories.get(name)["release"]
    dependency.newest = newest
    length            = len(numbers(pin))
    dependency.state  = "OUTDATED" if numbers(newest)[:length] > numbers(pin) else "newest"
    return dependency


def python_package(name, pin):
    dependency = Dependency(name + " (PyPI)", ".github/workflows", pin)
    resolve_version(dependency, json.loads(fetch("https://pypi.org/pypi/{}/json".format(name)))["info"]["version"])
    return dependency


def vulkan_sdk(repositories):
    """The shared tag, and whether glslang's known_good.json agrees with it."""
    shared = None
    for repository in VULKAN_SDK_GROUP:
        tags   = {tag for tag in repositories.get(repository)["tags"] if re.fullmatch(r"vulkan-sdk-[\d.]+", tag)}
        shared = tags if shared is None else shared & tags
    tag    = max(shared, key=numbers)
    lines  = ["Newest Vulkan SDK tag that all of the group have: " + tag]
    known  = json.loads(fetch("https://raw.githubusercontent.com/KhronosGroup/glslang/{}/known_good.json".format(tag)))
    for entry in known["commits"]:
        repository = entry["subrepo"]
        if repository not in ("KhronosGroup/SPIRV-Tools", "KhronosGroup/SPIRV-Headers"):
            continue
        commit = gh("repos/{}/commits/{}".format(repository, tag))["sha"]
        lines.append("  glslang known_good {} {}: {}".format(repository, entry["commit"][:10], "is the tag" if commit == entry["commit"] else "the tag is " + commit[:10]))
    return lines


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--only",         help="only the dependencies with this text in the name")
    parser.add_argument("--outdated",     action="store_true", help="leave out those that are the newest")
    parser.add_argument("--fork-commits", action="store_true", help="list the commits of each fork")
    arguments = parser.parse_args()

    repositories = Repositories()
    jobs         = []
    for dependency in cmake_packages():
        if dependency.name == "sqlite3":
            jobs.append((dependency, lambda d=dependency: resolve_sqlite(d)))
        elif dependency.repository is not None:
            jobs.append((dependency, lambda d=dependency: resolve_github(d, repositories, arguments.fork_commits)))
        else:
            jobs.append((dependency, lambda: None))
    for name, repository, path, pattern in COPIED_CODE:
        match      = re.search(pattern, read(path))
        dependency = Dependency(name, path, ".".join(match.groups()) if match else "?", repository)
        jobs.append((dependency, lambda d=dependency: resolve_copy(d, repositories)))
    actions, python = workflow_pins()
    makers = [(maker.__name__, maker) for maker in tools(repositories)]
    makers.append(("vcpkg", lambda: vcpkg(repositories)))
    makers.extend((name, lambda n=name, p=pin: action(n, p, repositories)) for name, pin in sorted(actions.items()))
    makers.extend((name, lambda n=name, p=pin: python_package(n, p)) for name, pin in sorted(python.items()))

    if arguments.only:
        jobs   = [job for job in jobs if arguments.only.lower() in job[0].name.lower()]
        makers = [maker for maker in makers if arguments.only.lower() in maker[0].lower()]

    dependencies = []
    failures     = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=8) as pool:
        futures = [(dependency.name, dependency, pool.submit(job)) for dependency, job in jobs]
        futures.extend((name, None, pool.submit(maker)) for name, maker in makers)
        shared = None if arguments.only else pool.submit(vulkan_sdk, repositories)
        for name, dependency, future in futures:
            try:
                result = future.result()
                dependencies.append(dependency or result)
            except Exception as error:
                failures.append("{}: {}".format(name, error))
        shared_lines = []
        if shared is not None:
            try:
                shared_lines = shared.result()
            except Exception as error:
                failures.append("Vulkan SDK group: {}".format(error))

    row = "{:<26} {:<42} {:<42} {:<9} {}"
    print(row.format("dependency", "pinned", "newest", "state", "place; note"))
    for dependency in dependencies:
        if arguments.outdated and (dependency.state == "newest"):
            continue
        print(row.format(dependency.name, str(dependency.pin), str(dependency.newest), dependency.state, "; ".join(filter(None, (dependency.place, dependency.note)))))
    for line in shared_lines:
        print(line)
    for failure in failures:
        print("FAILED " + failure)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
