#!/usr/bin/env python3
"""scripts/version.sh in small repositories: a release tag as it stands, the
release being worked on between tags, a newer tag over it, and no git at all.

usage: test/version_script.py      (meson runs it as version_script)
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

SCRIPT = Path(__file__).resolve().parent.parent / 'scripts' / 'version.sh'
NEXT = re.search(r'^NEXT=(\d+\.\d+\.\d+)$', SCRIPT.read_text(encoding='utf-8'), re.M).group(1)
# whoever runs this: no settings, hooks or identity of theirs
ENV = {k: v for k, v in os.environ.items() if not k.startswith('GIT_')}
ENV.update(GIT_CONFIG_GLOBAL=os.devnull, GIT_CONFIG_NOSYSTEM='1',
           GIT_AUTHOR_NAME='t', GIT_AUTHOR_EMAIL='t@example.org',
           GIT_COMMITTER_NAME='t', GIT_COMMITTER_EMAIL='t@example.org')

failures = 0


def check(what, got, pattern):
    global failures
    ok = re.fullmatch(pattern, got) is not None
    failures += not ok
    print(f"{'ok  ' if ok else 'FAIL'} {what}: {got}")


def main():
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        (root / 'scripts').mkdir()
        shutil.copy(SCRIPT, root / 'scripts')

        def git(*args):
            subprocess.run(['git', *args], cwd=root, env=ENV, check=True, stdout=subprocess.DEVNULL)

        def commit(name):
            (root / name).write_text(name, encoding='utf-8')
            git('add', '-A')
            git('commit', '-q', '-m', name)

        def version():
            env = dict(ENV, GIT_CEILING_DIRECTORIES=str(root.parent))
            return subprocess.run(['sh', 'scripts/version.sh'], cwd=root, env=env, check=True,
                                  capture_output=True, text=True).stdout.strip()

        n = re.escape(NEXT)
        check('no git', version(), f'{n}-unknown')
        git('init', '-q')
        commit('one')
        check('no tag', version(), f'v{n}-0-g[0-9a-f]+')
        (root / 'one').write_text('changed', encoding='utf-8')
        check('no tag, with local changes', version(), f'v{n}-0-g[0-9a-f]+-dirty')
        git('checkout', '-q', 'one')
        git('tag', 'v0.8.0')
        check('on an older tag', version(), r'v0\.8\.0')
        git('tag', 'temp-build')
        commit('two')
        check('after an older tag', version(), f'v{n}-pre-1-g[0-9a-f]+')
        (root / 'two').write_text('changed', encoding='utf-8')
        check('with local changes', version(), f'v{n}-pre-1-g[0-9a-f]+-dirty')
        git('checkout', '-q', 'two')
        git('tag', f'v{NEXT}')
        check('on the release tag', version(), f'v{n}')
        commit('three')
        check('after the release tag', version(), f'v{n}-1-g[0-9a-f]+')
        git('tag', 'v999.10.2')
        commit('four')
        check('after a newer tag', version(), r'v999\.10\.2-1-g[0-9a-f]+')
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
