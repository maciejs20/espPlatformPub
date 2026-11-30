# Public copy without history

`scripts/release/make_public.py` makes a source-available copy of a repository as a separate git repository (a
"pub repo") that holds no history of the source: each release replaces its tree and adds one commit. The copy of this
tree is `espPlatformPub`; each product makes its own `<product>Pub` with the same tool.

## What the tool does

1. Exports exactly the tracked tree of one git ref of `--src` (`git archive`): untracked or ignored files never go out.
2. Drops every path matched by `--exclude-file` (gitignore syntax, matched by git itself). The file is tracked in the
   repository it describes: this tree's is `public-exclude.txt`.
3. For each `--submodule <path>=<url>@<pub repo dir>`: writes the public `<url>` into `.gitmodules` and sets the
   gitlink of `<path>` to the HEAD commit of the already exported pub repo `<pub repo dir>`. A submodule of
   `.gitmodules` without a mapping is a failure (its private URL would go public), unless `--exclude-file` matches its
   path: then its section leaves `.gitmodules` (the file goes when empty) and no gitlink is written; products exclude
   their coding-rule submodule `docs/coding-rules/` this way.
4. Checks the exported tree in a temp directory:
   - `LICENSE` present, first line starts with `Required Notice:`;
   - no file above 5 MB; binary files only with an image, font, `.bin`, `.gz` or (since 0.54.2) `.zip` extension
     (every binary is listed; their content is not scanned);
   - no agent or supervisor path (`CLAUDE.md`, `CLAUDE.local.md`, `.claude/`, `nadzor/`, `todo/`);
   - every value of the deny-list of `scripts/build/scan_release.py` (minus the words named with `--allow-word`) and
     the machine's user name, each as a whole token, fail (printed masked); the `Required Notice:` line of `LICENSE`
     is not scanned for them (it holds the owner's public name);
   - reported as `WARN`, not failures: private addresses and home host names (`env_literals.py`; test fixtures need
     neutral private addresses), absolute machine paths (`/mnt/<dir>`, `/home/<user>`) and NAS metadata (`@eaDir`);
   - with `--strict` (product exports, since 0.34.0) absolute paths, NAS metadata (also in a file path) and private
     addresses fail instead, except private addresses in files matched by a `--fixture-glob` pattern and NAS metadata
     in an ignore rule file (`.gitignore`, the kept `--exclude-file`; since 0.53.1); home host names still warn.
5. Only when every check passes: creates `--out` with `git init` when missing (branch `main`, marker
   `.git/make-public`), replaces its tree with the export and commits it with `--author` as author and committer. A
   tree equal to the last commit adds no commit. An existing `--out` that is no pub repo of this tool is refused.

Exit codes: 0 exported (or clean dry run, or nothing changed), 1 a check failed (the pub repo is unchanged), 2 usage
error, missing git or deny-list, foreign `--out`, git error. Log: `/tmp/make-public-<basename of --out>.log` (kept,
excluded and binary files, every finding and warning).

## Options

| Option | Meaning |
|---|---|
| `--src <repo>` | source repository (required) |
| `--ref <git ref>` | ref whose tracked tree is exported, e.g. a release tag (required) |
| `--out <dir>` | pub repo directory, created when missing (required) |
| `--message <text>` | commit message of the pub commit, e.g. `Release 1.9.0` (required) |
| `--exclude-file <file>` | gitignore-style patterns of paths left out |
| `--author "Name <mail>"` | author and committer (default in `DEFAULT_AUTHOR`); never a private address |
| `--submodule <path>=<url>@<dir>` | repeatable; public URL and local pub repo of a submodule |
| `--denylist <file>` | deny-list; else `ESP_RELEASE_DENYLIST`, else `esp-release-denylist.txt` beside `--src` |
| `--allow-word <word>` | repeatable; a deny-list value allowed in the public text (e.g. a protocol name) |
| `--allow-text <text>` | repeatable; an exact text (any case) left out of every text check wherever it occurs, e.g. a public contact address that holds the machine's user name (since 0.54.0) or a quoted NAS metadata name in a file walker (since 0.54.1); the same value elsewhere still fails |
| `--strict` | absolute paths, NAS metadata and private addresses fail instead of warning |
| `--fixture-glob <pattern>` | repeatable; with `--strict`, private addresses in matching paths warn (fnmatch) |
| `--dry-run` | prints the kept files and the check results, writes nothing |

## Order

One numbering (op. 2026-11-15): a pub repo only receives copies of internal versions the operator declared stable;
work, fixes and version bumps happen in the internal repo, a pub commit is never edited by hand. Each export carries
exactly the internal version (`--message "<product> <version>"` from the internal tag `v<version>`) and gets the same
tag in the pub repo: `git -C <pub dir> tag -a v<version> -m "<product> <version>"`.

A product's pub repo points at the pub repo of this tree, so this tree goes first:

1. `espPlatformPub` from the espPlatform commit the product's `platform/` submodule points at (the release tag).
2. Each product, with `--submodule platform=https://github.com/maciejs20/espPlatformPub.git@<espPlatformPub dir>`.

Example for this tree:

    python3 scripts/release/make_public.py --src . --ref v0.16.0 --out ../espPlatformPub \
        --exclude-file public-exclude.txt --message "Release 0.16.0" --dry-run

Run it first with `--dry-run`, read the warnings, then without it. A product export runs with `--strict`.

Before the export of a product release, scan its images in public mode:
`python3 platform/scripts/build/scan_release.py --public <version dir>` (firmware) or `--public --tree <dir>` (the
unpacked application tree of a container image). It fails on startupPortal registration markers and, in the
firmware, on internal backlog and decision numbers (`Z-nn`, `L-nn`, ...). A word the product names publicly is
passed with the same `--allow-word <word>` as to `make_public.py` (since 0.53.0; e.g. a protocol name):
the scan then drops the deny-list values equal to it; the build machine's host and user names stay checked.

The deny-list is local and outside every repository (shared by the products of one machine); the operator keeps it.
Values the product itself uses publicly (for example the account name of the public submodule URL) go through
`--allow-word`, never by shortening the deny-list.

## Verify

- `git -C <out> log --format='%an <%ae> %s'`: one commit per release, public author.
- `git -C <out> ls-files | grep -E 'CLAUDE|coding-rules|nadzor|todo'`: empty.
- A product: clone its pub repo with the submodule taken from the local espPlatformPub
  (`git -c protocol.file.allow=always -c url.<espPlatformPub dir>.insteadOf=<public URL> clone --recurse-submodules
  <out> <temp dir>`) and run its native tests there with their own build directory.
- Self-test of the tool: `python3 scripts/release/test_make_public.py`.

## Publish on GitHub

Only on the operator's explicit approval, by hand, once per repository:

    gh repo create maciejs20/<name> --public --source <pub repo dir> --push

Later releases: `git -C <pub repo dir> push origin main` after the export, also only on approval.
