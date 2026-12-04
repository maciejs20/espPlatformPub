# PlatformIO pre script (first in chip_common) and command line tool: the board features of a build target.
#
# Build: reads the selected board spec (-D<BOARD_MACRO>=<dir> -D<VARIANT_MACRO>=<id> in build_src_flags), parses the
# `kFeatures_<class>` and `kModuleTypes_<class>` initializers of src/bsp/boards/<dir>/board_spec.h for the firmware
# class of the variant (its `Firmware::<Class>`, <class> = the enumerator in lower case: full, lite, tfbus) and the
# TF-Bus module types of `kTfbus` (none without it), leaves the directories of the
# switched-off features (scripts/build/features.py) out of the source filter and stops the build when the env's lib_ignore differs from
# the libraries of those features (PlatformIO reads lib_ignore before the scripts run, so the script cannot set
# it; it prints the expected list instead). Defines <ENV_MACRO> (the env name as a C string) for the project sources
# only. Prints the active features.
# Command line (no SCons): `python3 platform/scripts/build/board_features.py --check-all` does the same lib_ignore
# check for
# every env of src/bsp/boards/*/board.ini and platformio.ini, exit 1 with a list; `--list-envs` prints the board.ini
# envs;
# `--list-tiers` prints "<env> <tier>" for them (custom_build_tier, 1 when absent; a value other than 1, 2, 3 is an
# error naming the env, exit 2).
# Product names (macros, directories, blocks, feature table) come from the product's scripts/build/project_config.py.
# The parsers (spec features, variant, ini sections) are also used by copy_bins.py and check_targets.py.

import configparser
import glob
import os
import re
import sys

# SCons executes extra scripts without __file__ and runs them from the project directory, where the product's
# project_config.py names the shared scripts; a command line run finds the project from this file.
try:
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import project_paths  # noqa: E402
except NameError:
    sys.path.insert(0, os.path.join(os.getcwd(), "scripts", "build"))
import project_config  # noqa: E402
import features_base  # noqa: E402
import project_paths  # noqa: E402,F811

TYPES_H = project_config.TYPES_H
# Start of a kVariant_<id> initializer up to its `ota` field (lib/core/board_base VariantBase, fixed order).
_VARIANT_START = (r"kVariant_(\w+)\s*\{\s*\"(\w+)\"\s*,\s*([^,]+),\s*([^,]+),"
                  r"\s*PsramType::\w+\s*,\s*(true|false)")
_REF_RE = re.compile(r"\$\{([A-Za-z0-9_:.-]+)\.([A-Za-z0-9_.]+)\}")


# PC test envs without a board (platformio.ini): native tests and their coverage variant.
kHostEnvs = ("env:native", "env:native_cov")
# Ini options that carry the -D flags of a board env: build_flags reach every compile (framework, LVGL, lib/), so
# they hold only what a library reads (e.g. the *_CAP channel bounds of lib/plugins headers); build_src_flags reach
# only src/ (and test/), so the per-env flags there do not change the command line of the shared objects and the
# compiler cache serves them to every env of a chip (build speed-up, 2026-10-29).
FLAG_OPTIONS = ("build_flags", "build_src_flags")
# Macros only the project sources read: allowed only in build_src_flags (check_targets.py).
SRC_ONLY_MACROS = project_config.SRC_ONLY_MACROS


class SpecError(Exception):
    """A board spec or ini file that the parsers cannot read (message names the file and line)."""


def spec_path(root, board):
    """Path of the board spec header of board directory `board`."""
    return os.path.join(root, project_config.BOARDS_DIR, board, "board_spec.h")


def struct_fields(root, struct, header=TYPES_H):
    """Names of the fields of board_model::<struct> in declaration order (from `header` of lib/core/board_spec,
    board_types.h by default); comments removed, one or more names per declaration ("uint8_t a, b;")."""
    with open(os.path.join(root, header), encoding="utf-8") as f:
        m = re.search(r"struct %s\s*\{(.*?)\};" % struct, f.read(), re.S)
    if m is None:
        raise SpecError("%s: struct %s not found" % (header, struct))
    body = re.sub(r"//[^\n]*", "", m.group(1))
    return [name.strip() for decl in body.split(";") if decl.strip()
            for name in decl.strip().split(None, 1)[1].split(",")]


def feature_fields(root):
    """Names of the board_model::Features fields in declaration order (from board_types.h)."""
    return struct_fields(root, "Features")


def initializer(root, board, name):
    """(line number, text between the braces) of the `<name>{...};` initializer of the spec of `board`, the lines up
    to "};" joined; None when the spec has none."""
    path = spec_path(root, board)
    with open(path, encoding="utf-8") as f:
        lines = f.read().split("\n")
    for number, line in enumerate(lines, 1):
        if not re.search(r"\b%s\s*\{" % name, line):
            continue
        # An initializer longer than one 120-character line continues on the next lines up to "};".
        end = number
        while "};" not in line and end < len(lines):
            line = line.rstrip() + " " + lines[end].strip()
            end += 1
        m = re.search(r"\b%s\s*\{(.*)\};" % name, line)
        return number, (m.group(1) if m else None)
    return None


def class_names(root, board):
    """Firmware classes of board `board` in spec order (lower case, e.g. ["full", "tfbus"]): the classes with a
    `kFeatures_<class>` initializer."""
    with open(spec_path(root, board), encoding="utf-8") as f:
        return re.findall(r"\bkFeatures_(\w+)\s*\{", f.read())


def default_class(root, board):
    """The only class of board `board`; raises SpecError when it has none or several (an env names its variant)."""
    names = class_names(root, board)
    if len(names) != 1:
        raise SpecError("%s: %d firmware classes, the variant must choose one" % (spec_path(root, board), len(names)))
    return names[0]


def parse_bools(root, board, struct, cls=None):
    """dict field -> bool of the boolean block `struct` (Features, ModuleTypes) of class `cls` (the only class when
    None) of board `board`; raises SpecError (with the line number) when the block is missing or has another format or
    count."""
    cls = cls or default_class(root, board)
    name = "%s_%s" % (project_config.BOOL_BLOCKS[struct], cls)
    path = spec_path(root, board)
    fields = struct_fields(root, struct)
    found = initializer(root, board, name)
    if found is None:
        raise SpecError("%s: no %s initializer" % (path, name))
    number, body = found
    values = [v.strip() for v in body.split(",")] if body is not None else []
    if len(values) != len(fields) or any(v not in ("true", "false") for v in values):
        raise SpecError("%s:%d: %s must be 'inline constexpr %s %s{<%d x true|false>};' (continued lines allowed)"
                        % (path, number, name, struct, name, len(fields)))
    return {field: value == "true" for field, value in zip(fields, values)}


def parse_features(root, board, cls=None):
    """dict feature -> bool of class `cls` (the only class when None) of board `board`; raises SpecError (with the
    line number) on another format."""
    return parse_bools(root, board, "Features", cls)


def tfbus_type_fields(root):
    """Names of the fields of the nested boolean struct project_config names (TfbusSpec::module_types) in declaration
    order (from board_types.h); empty for a product without that block."""
    if project_config.TFBUS_BLOCK is None:
        return []
    struct, member = project_config.TFBUS_TYPES_STRUCT, project_config.TFBUS_TYPES_MEMBER
    with open(os.path.join(root, TYPES_H), encoding="utf-8") as f:
        m = re.search(r"struct %s\s*\{.*?struct\s*\{(.*?)\}\s*%s;" % (struct, member), f.read(), re.S)
    if m is None:
        raise SpecError("%s: %s::%s not found" % (TYPES_H, struct, member))
    decl = re.sub(r"//[^\n]*", "", m.group(1)).strip().rstrip(";")
    return [name.strip() for name in decl.split(None, 1)[1].split(",")]


def parse_tfbus_types(root, board):
    """dict TfbusSpec::module_types field -> bool of board `board` (`kTfbus{uart, tx, rx, de, {<bools>}}`; every
    field false without a kTfbus block); raises SpecError on another format."""
    fields = tfbus_type_fields(root)
    if not fields:
        return {}
    found = initializer(root, board, project_config.TFBUS_BLOCK)
    if found is None:
        return {field: False for field in fields}
    number, body = found
    m = re.search(r"\{([^{}]*)\}\s*$", body or "")
    values = [v.strip() for v in m.group(1).split(",")] if m else []
    if len(values) != len(fields) or any(v not in ("true", "false") for v in values):
        raise SpecError("%s:%d: %s must end with the module types {<%d x true|false>}"
                        % (spec_path(root, board), number, project_config.TFBUS_BLOCK, len(fields)))
    return {field: value == "true" for field, value in zip(fields, values)}


def variant_class(root, board, variant):
    """Firmware class (lower case) of variant `variant` of board `board`; raises SpecError for an unknown variant."""
    variants = parse_variants(root, board)
    if variant not in variants:
        raise SpecError("%s: no variant %s" % (spec_path(root, board), variant))
    return variants[variant]["firmware"]


def enumerators(root, enum, header=TYPES_H):
    """Names of the enumerators of `enum class <enum>` in `header` of lib/core/board_spec (board_types.h by default),
    in declaration order; comments removed."""
    with open(os.path.join(root, header), encoding="utf-8") as f:
        m = re.search(r"enum class %s\b[^{]*\{(.*?)\};" % enum, f.read(), re.S)
    if m is None:
        raise SpecError("%s: enum class %s not found" % (header, enum))
    body = re.sub(r"//[^\n]*", "", m.group(1))
    return [item.split("=")[0].strip() for item in body.split(",") if item.strip()]


def parse_rtc_chip(root, board):
    """Enumerator of the chip enum of project_config (RtcChip) the spec of `board` names (the one `<enum>::<name>`
    outside comments); raises SpecError when there is none or more than one."""
    path = spec_path(root, board)
    with open(path, encoding="utf-8") as f:
        code = re.sub(r"//[^\n]*", "", f.read())
    enum = project_config.RTC_CHIP_ENUM
    found = set(re.findall(r"\b%s::(\w+)" % enum, code))
    if len(found) != 1:
        raise SpecError("%s: the spec must name exactly one %s::<chip>, names %s"
                        % (path, enum, sorted(found) or "none"))
    return found.pop()


def parse_flags(root, board, build_flags=None):
    """The names of features.py entries of board `board` built with `build_flags` (the env's flags as a list or text;
    their -D<VARIANT_MACRO> chooses the firmware class, the only class without them), each with its value: every Features
    field and every field of the blocks of project_config.CLASS_FLAG_PREFIXES ("module_types.<field>") of that class,
    every test env switch "build.<MACRO>" of the table (on only when the flags define -D<MACRO>=1) and, when
    project_config names them, every TfbusSpec::module_types field ("tfbus_types.<field>") and every RtcChip enumerator
    ("rtc_chip.<enumerator>", on only for the spec's chip)."""
    variant = flag_value(build_flags, project_config.VARIANT_MACRO) if build_flags is not None else None
    cls = variant_class(root, board, variant) if variant is not None else default_class(root, board)
    flags = parse_features(root, board, cls)
    for macro in features_base.build_flag_macros(project_config.FEATURES):
        on = build_flags is not None and flag_value(build_flags, macro) == "1"
        flags[features_base.BUILD_FLAG_PREFIX + macro] = on
    for struct, prefix in project_config.CLASS_FLAG_PREFIXES.items():
        for field, value in parse_bools(root, board, struct, cls).items():
            flags[prefix + field] = value
    if project_config.TFBUS_TYPES_PREFIX is not None:
        for field, value in parse_tfbus_types(root, board).items():
            flags[project_config.TFBUS_TYPES_PREFIX + field] = value
    if project_config.RTC_CHIP_PREFIX is not None:
        chip = parse_rtc_chip(root, board)
        for name in enumerators(root, project_config.RTC_CHIP_ENUM):
            flags[project_config.RTC_CHIP_PREFIX + name] = name == chip
    return flags


def _number(text):
    """Integer value of a C++ constant expression of the form `N`, `0xN`, `Nu` or `Nu << S`."""
    parts = [p.strip().rstrip("uU") for p in text.split("<<")]
    value = int(parts[0], 0)
    return value << int(parts[1], 0) if len(parts) == 2 else value


def parse_variants(root, board):
    """dict variant id -> {"flash_bytes", "psram_bytes", "ota", "firmware"} of board `board` (kVariant_<id>
    initializers; "firmware" the class in lower case: full, lite, tfbus). With project_config.VARIANT_CLASS_ENUM None
    an initializer names no class and "firmware" is the only class of the board."""
    with open(spec_path(root, board), encoding="utf-8") as f:
        text = f.read()
    enum = project_config.VARIANT_CLASS_ENUM
    pattern = _VARIANT_START + (r"[^;]*?%s::(\w+)\s*\}" % enum if enum else r"[^;]*?\}")
    variants = {}
    for m in re.finditer(pattern, text):
        variants[m.group(2)] = {"flash_bytes": _number(m.group(3)), "psram_bytes": _number(m.group(4)),
                                "ota": m.group(5) == "true",
                                "firmware": m.group(6).lower() if enum else default_class(root, board)}
    return variants


def parse_chip(root, board):
    """Chip enumerator name of the spec (e.g. "Esp32S3"); None when not found."""
    with open(spec_path(root, board), encoding="utf-8") as f:
        m = re.search(r"Chip::(\w+)", f.read())
    return m.group(1) if m else None


def flag_value(flags, name):
    """Value of -D<name>=<value> in the list/str of build flags; None when absent."""
    m = re.search(r"-D%s=(\S+)" % name, " ".join(flags) if isinstance(flags, list) else flags)
    return m.group(1) if m else None


def project_flags(env):
    """Every -D flag of the SCons env `env` of a build (build_flags then build_src_flags of its config) as a list."""
    return [f for option in FLAG_OPTIONS for f in env.GetProjectOption(option, [])]


def split_list(value):
    """Items of an ini list value (newline or comma separated, ';' comments removed)."""
    items = []
    for line in value.split("\n"):
        line = line.split(";", 1)[0]
        items.extend(i.strip() for i in line.split(",") if i.strip())
    return items


def check_lib_ignore(env_name, flags, lib_ignore):
    """Error text when `lib_ignore` differs from the libraries of the switched-off features; None when equal."""
    _, expected = features_base.excluded(flags, project_config.FEATURES)
    if sorted(set(lib_ignore)) == expected:
        return None
    return "%s: lib_ignore must be [%s], is [%s]" % (env_name, ", ".join(expected), ", ".join(sorted(lib_ignore)))


class Ini:
    """platformio.ini + every src/bsp/boards/*/board.ini, with `extends` and ${section.option} resolved."""

    def __init__(self, root):
        """Reads the ini files of project `root`; raises SpecError on a file configparser rejects."""
        self.board_ini = sorted(glob.glob(os.path.join(root, project_config.BOARDS_DIR, "*", "board.ini")))
        self.parser = configparser.ConfigParser(interpolation=None, strict=False, inline_comment_prefixes=None)
        self.parser.optionxform = str
        try:
            # The tree's [platform_common] (platform/ in a product, the root in the tree), so ${platform_common.x}
            # references resolve as PlatformIO resolves them through extra_configs.
            common = [p for p in (os.path.join(root, "platform", "platformio_common.ini"),
                                  os.path.join(root, "platformio_common.ini")) if os.path.isfile(p)][:1]
            self.parser.read([os.path.join(root, "platformio.ini")] + common + self.board_ini, encoding="utf-8")
        except configparser.Error as exc:
            raise SpecError(str(exc))
        self.env_board_dir = {}
        for path in self.board_ini:
            local = configparser.ConfigParser(interpolation=None, strict=False)
            local.read(path, encoding="utf-8")
            for section in local.sections():
                if section.startswith("env:"):
                    self.env_board_dir[section[4:]] = os.path.basename(os.path.dirname(path))

    def envs(self):
        """Names of every env (without "env:"), the host test envs (native, native_cov) and the product's other envs
        without a board (project_config.NON_BOARD_ENVS, names without "env:"; optional) excluded."""
        other = tuple("env:" + name for name in getattr(project_config, "NON_BOARD_ENVS", ()))
        return [s[4:] for s in self.parser.sections() if s.startswith("env:") and s not in kHostEnvs + other]

    def get(self, section, option, depth=0):
        """Resolved value of `option` in `section` following `extends`; "" when absent."""
        if depth > 16:
            raise SpecError("[%s]: extends/interpolation too deep" % section)
        if self.parser.has_option(section, option):
            raw = self.parser.get(section, option)
            return _REF_RE.sub(lambda m: self.get(m.group(1), m.group(2), depth + 1), raw)
        if self.parser.has_option(section, "extends"):
            for parent in split_list(self.parser.get(section, "extends")):
                if self.parser.has_section(parent):
                    value = self.get(parent, option, depth + 1)
                    if value:
                        return value
        return ""

    def flags(self, env_name):
        """Every -D flag of env `env_name` (resolved build_flags and build_src_flags, one text)."""
        return "\n".join(self.get("env:" + env_name, option) for option in FLAG_OPTIONS)


def check_all(root):
    """Errors of the lib_ignore check of every env (list of texts; empty = consistent)."""
    errors = []
    ini = Ini(root)
    for env_name in ini.envs():
        section = "env:" + env_name
        flags = ini.flags(env_name)
        board = flag_value(flags, project_config.BOARD_MACRO)
        if board is None:
            errors.append("%s: no -D%s in build_src_flags" % (env_name, project_config.BOARD_MACRO))
            continue
        try:
            feature_flags = parse_flags(root, board, flags)
        except (SpecError, OSError) as exc:
            errors.append("%s: %s" % (env_name, exc))
            continue
        error = check_lib_ignore(env_name, feature_flags, split_list(ini.get(section, "lib_ignore")))
        if error:
            errors.append(error)
    return errors


def src_filter_entry(path):
    """PlatformIO source filter item that leaves out project path `path` (a directory ends with "/"): filter paths are
    relative to src/, so "src/x" gives "-<x>" and a path of another tree, "platform/src/x", "-<../platform/src/x>"."""
    return "-<%s>" % (path[len("src/"):] if path.startswith("src/") else "../" + path)


def _scons_main(env):
    """Pre-script body: sets SRC_FILTER and the env name macro for the selected board; stops on a lib_ignore
    mismatch."""
    root = env.subst("$PROJECT_DIR")
    env_name = env.subst("$PIOENV")
    build_flags = project_flags(env)
    board = flag_value(build_flags, project_config.BOARD_MACRO)
    if board is None:
        sys.stderr.write("[board-features] error: %s has no -D%s in build_src_flags\n"
                         % (env_name, project_config.BOARD_MACRO))
        env.Exit(1)
    try:
        flags = parse_flags(root, board, build_flags)
    except (SpecError, OSError) as exc:
        sys.stderr.write("[board-features] error: %s\n" % exc)
        env.Exit(1)
    error = check_lib_ignore(env_name, flags, env.GetProjectOption("lib_ignore", []))
    if error:
        sys.stderr.write("[board-features] error: %s (features.py)\n" % error)
        env.Exit(1)
    # Build env name for the firmware (board_status::env(), /api/status "board.env"), only for the project sources
    # like the other per-env flags (FLAG_OPTIONS); the single quotes keep the C string quotes through the flag parser.
    env.Append(SRC_BUILD_FLAGS=["-D%s='\"%s\"'" % (project_config.ENV_MACRO, env_name)])
    dirs, _ = features_base.excluded(flags, project_config.FEATURES)
    # The default filter of PlatformIO stays first.
    src_filter = list(env.get("SRC_FILTER") or ["+<*>", "-<.git/>", "-<.svn/>"])
    src_filter += project_config.EXTRA_SRC_FILTER
    src_filter += [src_filter_entry(d) for d in dirs]
    env.Replace(SRC_FILTER=src_filter)
    print("[board-features] %s: %s" % (board, ", ".join(n for n, on in flags.items() if on)))
    if dirs:
        print("[board-features] excluded: %s" % ", ".join(dirs))


# Build tiers of an env (option custom_build_tier of its section or of a section it extends); build_all.sh --tier.
kTiers = ("1", "2", "3")


def env_tiers(ini):
    """[(env, tier)] of every board.ini env of `ini` in file order, tier an int; an env without custom_build_tier is
    tier 1. Raises SpecError naming the env when the value is not 1, 2 or 3."""
    result = []
    for env_name in ini.env_board_dir:
        value = ini.get("env:" + env_name, "custom_build_tier").strip()
        if value and value not in kTiers:
            raise SpecError("env:%s: custom_build_tier '%s' is not 1, 2 or 3" % (env_name, value))
        result.append((env_name, int(value or "1")))
    return result


def _cli():
    """`--check-all`: exit 0 when every env is consistent, 1 with the list otherwise. `--list-envs`: every env of the
    board.ini files, one per line, file by file. `--list-tiers`: the same with the tier ("<env> <tier>"); a bad tier
    value prints the error and exits 2 (build_all.sh)."""
    root = project_paths.PROJECT_DIR
    if sys.argv[1:] == ["--list-tiers"]:
        try:
            print("\n".join("%s %d" % pair for pair in env_tiers(Ini(root))))
        except SpecError as exc:
            sys.stderr.write("board_features: %s\n" % exc)
            return 2
        return 0
    if sys.argv[1:] == ["--list-envs"]:
        print("\n".join(Ini(root).env_board_dir))
        return 0
    if sys.argv[1:] != ["--check-all"]:
        sys.stderr.write("usage: python3 platform/scripts/build/board_features.py --check-all | --list-envs | --list-tiers\n")
        return 2
    errors = check_all(root)
    for error in errors:
        print("board_features: %s" % error)
    return 1 if errors else 0


try:
    _IMPORT = Import  # noqa: F821 – provided by PlatformIO (SCons) only when run as an extra script
except NameError:
    _IMPORT = None

if _IMPORT is not None:
    _IMPORT("env")
    _scons_main(env)  # noqa: F821
elif __name__ == "__main__":
    sys.exit(_cli())
