#!/usr/bin/env python3
"""Makes the release packages of editor, power_deluxe and bfxr (doc/building.md "Release packages").

Configures and builds build_release_<platform>/, makes an archive of each program with CPack and SHA256SUMS over the
archives, and keeps the symbols of the stripped files: beside them on Linux (<file>.debug), in symbols/ of the build tree on
macOS (<file>.dSYM) and Windows (<file>.pdb).
"""
import argparse
import concurrent.futures
import gzip
import hashlib
import io
import os
import re
import shutil
import stat
import subprocess
import sys
import tarfile
import time as clock
import zipfile
from pathlib import Path

ROOT     = Path(__file__).resolve().parent.parent
PROGRAMS = ["editor", "power_deluxe", "bfxr"]

# The programs whose package has a manual; scripts/<program>_manual.py makes it
MANUAL_PROGRAMS = ["editor", "power_deluxe"]

# What the install rules (cmake/package.cmake) take from the repository
PACKAGE_SOURCES = ["config", "res", "src/erhe/LICENSE", "src/power_deluxe/icons", *(f"src/{program}/README.txt" for program in PROGRAMS)]

# What this script writes into the output directory, and so may remove there
ARCHIVE_NAME = re.compile(r"(editor|power_deluxe|bfxr)-\d+(?:\.\d+)*-(?:linux|macos|windows)-[^-.]+\.(?:tar\.gz|zip)")
SYMBOLS_NAME = re.compile(r"(?:editor|power_deluxe|bfxr|lib[^/]+\.so[.\w-]*)\.debug")


class Package_error(Exception):
    pass


def run(command, **options):
    """Runs a command whose output is of interest only when it fails."""
    result = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace", **options)
    if result.returncode != 0:
        raise Package_error(f"{' '.join(str(part) for part in command)}\n{result.stdout}\nended with {result.returncode}")
    return result.stdout


def run_shown(command):
    print("+ " + " ".join(str(part) for part in command), flush=True)
    result = subprocess.run(command, cwd=ROOT)
    if result.returncode != 0:
        raise Package_error(f"ended with {result.returncode}")


def git(*arguments):
    return run(["git", "-C", str(ROOT), *arguments])


def get_platform():
    if sys.platform == "win32":
        return "windows"
    return "macos" if sys.platform == "darwin" else "linux"


def read_cache(build):
    """The variables of CMakeCache.txt."""
    path = build / "CMakeCache.txt"
    if not path.is_file():
        raise Package_error(f"{build} is not configured")
    entries = {}
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        match = re.match(r"([^#/][^:=]*):[A-Z]+=(.*)", line)
        if match:
            entries[match[1]] = match[2]
    return entries


def make_package_source(directory):
    """The files of the commit: a working tree has more files, and the user's edits."""
    try:
        if directory.exists():
            shutil.rmtree(directory)
        directory.mkdir(parents=True)
    except OSError as error:
        raise Package_error(f"{directory} can not be made anew, a program or another run may use it: {error}") from error
    # git archive writes the line ends that a checkout would have
    archive = subprocess.run(["git", "-C", str(ROOT), "-c", "core.autocrlf=false", "-c", "core.eol=lf", "archive", "--format=tar", "HEAD", "--", *PACKAGE_SOURCES], stdout=subprocess.PIPE, check=True)
    with tarfile.open(fileobj=io.BytesIO(archive.stdout)) as tar:
        tar.extractall(directory, filter="data")


def configure(platform, package_source):
    script = ROOT / "scripts" / f"configure_release_{platform}{'.bat' if platform == 'windows' else '.sh'}"
    if not script.is_file():
        raise Package_error(f"There is no scripts/{script.name} (doc/plans/releases.md step 9)")
    run_shown([str(script), f"-DERHE_PACKAGE_SOURCE_DIR={package_source.as_posix()}"])


def parse_manuals(parser, values):
    """{program: file} of the --manual <program>=<file> options."""
    manuals = {}
    for value in values:
        program, separator, file = value.partition("=")
        if not separator or not file or program not in MANUAL_PROGRAMS:
            parser.error(f"--manual {value}: <program>=<file> expected, with {' or '.join(MANUAL_PROGRAMS)}")
        if program in manuals:
            parser.error(f"--manual is given twice for {program}")
        manuals[program] = Path(file)
    return manuals


def add_manual(program, manual, binary, package_source):
    """doc/<program>/manual.html of the package source: the file that was built before, or a new one with the pictures of this program."""
    target = package_source / "doc" / program / "manual.html"
    target.parent.mkdir(parents=True)
    if manual:
        shutil.copyfile(manual, target)
    else:
        run_shown([sys.executable, str(ROOT / "scripts" / f"{program}_manual.py"), f"--{program}", str(binary), "--output", str(target)])


def find_program(build, program):
    suffix = ".exe" if os.name == "nt" else ""
    for directory in (build / "bin" / "Release", build / "bin"): # of a multi-config generator, and of Ninja
        path = directory / (program + suffix)
        if path.is_file():
            return path
    raise Package_error(f"{program} is not built in {build}")


def check_commit(path, program, describe):
    """The program tells its commit, and the resource files are those of the present one."""
    line = run([str(path), "--version"]).strip()
    if not line.endswith(f"({describe})"):
        raise Package_error(f"{program} is '{line}', and the repository is at {describe}: build it again")
    print(line)


def normalize_tar(source, target, time):
    """Rewrites a .tar.gz with nothing of the machine: CPack stores the name of the user, the umask and the present time."""
    def normalize(member):
        member.uid = member.gid = 0
        member.uname = member.gname = ""
        member.mtime = time
        is_executable = member.isdir() or ((member.mode & 0o100) != 0)
        member.mode = 0o755 if is_executable else 0o644
        return member

    with tarfile.open(source) as reader, open(target, "wb") as file:
        with gzip.GzipFile(filename="", mode="wb", fileobj=file, mtime=time) as stream, tarfile.open(fileobj=stream, mode="w") as writer:
            for member in sorted(reader.getmembers(), key=lambda member: member.name):
                writer.addfile(normalize(member), reader.extractfile(member) if member.isfile() else None)


def normalize_zip(source, target, time):
    """The same for a .zip: CPack stores the number of the user, the umask and the present time. Links stay links."""
    with zipfile.ZipFile(source) as reader, zipfile.ZipFile(target, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as writer:
        for member in sorted(reader.infolist(), key=lambda member: member.filename):
            entry = zipfile.ZipInfo(member.filename, clock.gmtime(time)[:6])
            entry.create_system = 3 # Unix: the upper half of external_attr is the mode
            entry.compress_type = zipfile.ZIP_STORED if member.is_dir() else zipfile.ZIP_DEFLATED
            mode = member.external_attr >> 16
            if stat.S_ISLNK(mode):
                mode = stat.S_IFLNK | 0o755
            elif member.is_dir():
                mode = stat.S_IFDIR | 0o755
                entry.external_attr = 0x10 # the directory flag of MS-DOS
            else:
                mode = stat.S_IFREG | (0o755 if (mode & 0o100) != 0 else 0o644)
            entry.external_attr |= mode << 16
            writer.writestr(entry, reader.read(member))


def pack(build, output, program, time):
    """One archive, by the CPack configuration that erhe_install_program() has written."""
    work = build / "cpack" / program
    shutil.rmtree(work, ignore_errors=True)
    run(["cpack", "--config", str(build / f"CPack_{program}.cmake"), "-C", "Release"], cwd=build)
    archives = [path for path in work.iterdir() if path.is_file()]
    if len(archives) != 1:
        raise Package_error(f"cpack made {len(archives)} archives of {program}")
    for old in output.iterdir():
        name = ARCHIVE_NAME.fullmatch(old.name)
        if name and name[1] == program:
            old.unlink()
    archive = output / archives[0].name
    if archive.name.endswith(".tar.gz"):
        normalize_tar(archives[0], archive, time)
    elif "-macos-" in archive.name:
        normalize_zip(archives[0], archive, time)
    else:
        shutil.move(archives[0], archive)
    shutil.rmtree(work)
    return archive


def keep_symbols(cache, output, binary):
    """The debugger finds the file by the build ID or by the command symbol-file."""
    run([cache["CMAKE_OBJCOPY"], "--only-keep-debug", "--compress-debug-sections", str(binary), str(output / (binary.name + ".debug"))])


def keep_dsym(output, binary):
    """lldb and atos find the bundle by the UUID of the file. The object files of the build have to be there still."""
    target = output / (binary.name + ".dSYM")
    shutil.rmtree(target, ignore_errors=True)
    run(["dsymutil", str(binary), "-o", str(target)])


def get_packed_libraries(archive):
    """The names of the shared libraries in a .tar.gz, or in a .zip of macOS."""
    if archive.name.endswith(".zip"):
        with zipfile.ZipFile(archive) as file:
            return [Path(member.filename).name for member in file.infolist() if member.filename.endswith(".dylib") and not stat.S_ISLNK(member.external_attr >> 16)]
    with tarfile.open(archive) as tar:
        return [Path(member.name).name for member in tar.getmembers() if member.isfile() and (".so" in Path(member.name).name)]


def find_unstripped_libraries(archive, build):
    names = get_packed_libraries(archive)
    paths = [next((path for path in (build / "bin" / name, build / "lib" / name) if path.is_file()), None) for name in names]
    if None in paths:
        raise Package_error(f"The unstripped files of {', '.join(names)} are not all in bin/ and lib/ of {build}")
    return paths


def get_packed_binaries(archive):
    """The names of the programs and libraries in a .zip of Windows."""
    with zipfile.ZipFile(archive) as file:
        return [Path(name).name for name in file.namelist() if Path(name).suffix.lower() in (".exe", ".dll")]


def keep_pdb_files(archives, build, symbols):
    """The .pdb of every binary that this build has linked; those of the C runtime are on the symbol server of Microsoft."""
    binaries = build / "bin" / "Release"
    shutil.rmtree(symbols, ignore_errors=True) # all of it is of this run, as on macOS
    symbols.mkdir()
    names = {name for archive in archives for name in get_packed_binaries(archive) if (binaries / name).is_file()}
    for name in sorted(names):
        pdb = (binaries / name).with_suffix(".pdb")
        if not pdb.is_file():
            raise Package_error(f"{name} has no {pdb.name} in {binaries}")
        shutil.copy2(pdb, symbols / pdb.name)


def find_archives(output):
    return sorted(path for path in output.iterdir() if ARCHIVE_NAME.fullmatch(path.name))


def remove_old_symbols(output):
    """Those of files that no archive in the directory has any more."""
    needed = set()
    for archive in find_archives(output):
        needed.add(ARCHIVE_NAME.fullmatch(archive.name)[1])
        needed.update(get_packed_libraries(archive))
    for path in output.iterdir():
        if SYMBOLS_NAME.fullmatch(path.name) and (path.name.removesuffix(".debug") not in needed):
            path.unlink()


def keep_macos_symbols(build, binaries, archives):
    """All of symbols/ is of this run: the directory is an artifact of the release workflow."""
    symbols = build / "symbols"
    shutil.rmtree(symbols, ignore_errors=True)
    symbols.mkdir()
    files = set(binaries)
    for archive in archives:
        files.update(find_unstripped_libraries(archive, build))
    with concurrent.futures.ThreadPoolExecutor() as executor:
        list(executor.map(lambda binary: keep_dsym(symbols, binary), sorted(files)))


def write_checksums(output):
    archives = find_archives(output)
    lines = [f"{hashlib.sha256(path.read_bytes()).hexdigest()}  {path.name}\n" for path in archives]
    (output / "SHA256SUMS").write_bytes("".join(lines).encode("ascii"))


def make_packages(arguments):
    platform = get_platform()
    programs = [program for program in PROGRAMS if program in (arguments.programs or PROGRAMS)]
    build    = ROOT / f"build_release_{platform}"
    output   = arguments.output.resolve() if arguments.output else (build / "packages")

    if git("status", "--porcelain", "--untracked-files=no").strip() and not arguments.allow_dirty:
        raise Package_error("The working tree has changes that are not committed. --allow-dirty packs the programs with them "
                            "(their version says -dirty) and the resource files of the commit")
    describe = git("describe", "--tags", "--always", "--dirty").strip() # as src/erhe/version/generate_version.cmake

    with_manual = [program for program in programs if program in MANUAL_PROGRAMS and program not in arguments.no_manual]
    for program in with_manual:
        manual = arguments.manuals.get(program)
        if manual and not manual.is_file():
            raise Package_error(f"There is no manual {manual}")
        if not manual and not shutil.which("pandoc"):
            raise Package_error(f"pandoc is missing, which makes the manual of {program}: install it, or name a manual.html with --manual {program}=<file>")

    package_source = build / "package_source"
    make_package_source(package_source)
    if not arguments.no_build:
        configure(platform, package_source)
        jobs = ["-j", str(arguments.jobs)] if arguments.jobs else []
        if platform == "windows" and not jobs: # MSBuild builds one project at a time without it, each with a compiler per thread
            jobs = ["-j", str(max(1, (os.cpu_count() or 1) // 2))]
        run_shown(["cmake", "--build", str(build), "--config", "Release", *jobs, "--target", *programs])
    cache = read_cache(build)
    if Path(cache.get("ERHE_PACKAGE_SOURCE_DIR", "")) != package_source:
        raise Package_error(f"{build} was not configured by this script: run it without --no-build")

    binaries = {program: find_program(build, program) for program in programs}
    for program, path in binaries.items():
        check_commit(path, program, describe)

    for program in with_manual: # one after another: each draws
        add_manual(program, arguments.manuals.get(program), binaries[program], package_source)

    time = int(git("log", "-1", "--format=%ct"))
    output.mkdir(parents=True, exist_ok=True)
    with concurrent.futures.ThreadPoolExecutor() as executor:
        archives = list(executor.map(lambda program: pack(build, output, program, time), programs))
        if platform == "linux":
            files = set(binaries.values())
            for archive in archives:
                files.update(find_unstripped_libraries(archive, build))
            list(executor.map(lambda binary: keep_symbols(cache, output, binary), sorted(files)))
            remove_old_symbols(output)
    if platform == "macos":
        keep_macos_symbols(build, binaries.values(), archives)
    elif platform == "windows":
        keep_pdb_files(archives, build, build / "symbols")
    write_checksums(output)

    for archive in archives:
        print(f"{archive}  {archive.stat().st_size / (1024 * 1024):.1f} MiB")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("programs", nargs="*", metavar="program", help=f"of {', '.join(PROGRAMS)}; all without one")
    parser.add_argument("--no-build", action="store_true", help="pack what is built, without configuring and building")
    parser.add_argument("--allow-dirty", action="store_true", help="pack also when the working tree has uncommitted changes")
    parser.add_argument("--output", type=Path, help="directory of the archives (default: build_release_<platform>/packages)")
    parser.add_argument("--manual", action="append", default=[], metavar="program=file",
                        help="manual.html that scripts/<program>_manual.py has made, for editor or power_deluxe; once per program (default: made here, which needs pandoc and Pillow)")
    parser.add_argument("--no-manual", action="append", default=[], choices=MANUAL_PROGRAMS, help="pack this program without a manual; once per program")
    parser.add_argument("--jobs", "-j", type=int, help="compile jobs")
    arguments = parser.parse_args()
    unknown = [program for program in arguments.programs if program not in PROGRAMS]
    if unknown:
        parser.error(f"unknown program {unknown[0]}")
    arguments.manuals = parse_manuals(parser, arguments.manual)
    both = sorted(set(arguments.manuals) & set(arguments.no_manual))
    if both:
        parser.error(f"--manual and --no-manual are both given for {both[0]}")
    try:
        make_packages(arguments)
    except Package_error as error:
        print(f"package.py: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
