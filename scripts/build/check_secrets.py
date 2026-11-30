Import("env")

# Dane dostępowe nigdy nie trafiają do repozytorium:
#  - src/app/secrets.h (Wi-Fi, hasło administratora) i platformio_local*.ini
#    (hasło OTA) są w .gitignore,
#  - ten skrypt (przed każdą kompilacją) przerywa build, gdy któryś z nich jest
#    śledzony przez git albo przestał być ignorowany,
#  - ustawia też core.hooksPath = scripts/git-hooks: hak pre-commit blokuje commit
#    tych plików także bez kompilacji (np. "git add -f").
# Poza repozytorium git (albo bez gita) sprawdzenie jest pomijane.

import glob
import os
import sys

PROJECT_DIR = env.subst("$PROJECT_DIR")
sys.path.insert(0, os.path.join(PROJECT_DIR, "scripts", "build"))
import project_config  # noqa: E402,F401 (names the shared scripts)
from gen_common import git  # noqa: E402

HOOKS_DIR = "scripts/git-hooks"
# ta sama lista co w scripts/git-hooks/pre-commit
PROTECTED = ["src/app/secrets.h", "platformio_local.ini"]
PROTECTED += sorted(
    os.path.basename(p) for p in glob.glob(os.path.join(PROJECT_DIR, "platformio_local*.ini"))
    if os.path.basename(p) not in PROTECTED
)


def _check():
    if git(PROJECT_DIR, "rev-parse", "--is-inside-work-tree") != "true":
        print("[check-secrets] poza repozytorium git - pominięte")
        return
    errors = []
    for path in PROTECTED:
        if git(PROJECT_DIR, "ls-files", "--error-unmatch", path) is not None:
            errors.append("%s jest śledzony przez git - usuń z indeksu: git rm --cached %s" % (path, path))
        elif git(PROJECT_DIR, "check-ignore", "-q", path) is None:
            errors.append("%s nie jest ignorowany - przywróć wpis w .gitignore" % path)

    hooks = git(PROJECT_DIR, "config", "--get", "core.hooksPath")
    if hooks is None:
        if git(PROJECT_DIR, "config", "core.hooksPath", HOOKS_DIR) is None:
            errors.append("nie udało się ustawić core.hooksPath = %s" % HOOKS_DIR)
        else:
            print("[check-secrets] git: core.hooksPath = %s (blokada commitu danych dostępowych)" % HOOKS_DIR)
    elif hooks != HOOKS_DIR:
        print("[check-secrets] UWAGA: core.hooksPath = %s - hak %s/pre-commit nie działa" % (hooks, HOOKS_DIR))

    if errors:
        for e in errors:
            sys.stderr.write("[check-secrets] BŁĄD: %s\n" % e)
        env.Exit(1)
    print("[check-secrets] OK")


_check()
