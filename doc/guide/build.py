#!/usr/bin/env python3
# /// script
# dependencies = [
#   "markdown",
#   "pygments",
# ]
# ///
"""Markdown user guide builder: doc/guide/*.md -> <out>/index.html + <out>/<slug>/.

Usage (from burr-tools repo root):
    uv run doc/guide/build.py                      # writes gendoc/guide/
    uv run doc/guide/build.py --out /path/to/guide # writes to a custom dir

No manual installs: uv resolves the pinned dependencies above on first run.
Theme lives in doc/guide/style.css (copied to <out>, linked, not inlined).

Sources are the doc/guide/*.md chapter files (title/nav_order front matter).
Images live in doc/guide/img/ next to them. Internal '#Label' links are
rewritten to '<page>/#Label' when the label lives on another chapter page.
Generated HTML is built in CI (and locally via `just guide`), not committed.
"""
import argparse
import re
import shutil
import sys
from pathlib import Path

import markdown

ROOT = Path(__file__).resolve().parent
SRC = ROOT
DEFAULT_OUT = ROOT.parents[1] / 'gendoc' / 'guide'

MD_EXT = ['def_list', 'attr_list', 'toc', 'sane_lists', 'smarty',
          'fenced_code', 'codehilite']
MD_EXT_CONFIGS = {'codehilite': {'guess_lang': False, 'css_class': 'codehilite'}}


TEMPLATE = '''<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>{title} — BurrTools User Guide</title>
<link rel="stylesheet" href="{css_href}">
</head>
<body>
<nav class="top">
  <a class="brand" href="{root}">BurrTools{version_badge}</a>
  <div class="links">
    <a href="{root}">Home</a>
    <a href="{sitehome}">All on one page</a>
    {switch_link}
    <a href="{api_url}">API reference</a>
    <a href="https://github.com/burr-tools/burr-tools">GitHub</a>
  </div>
</nav>
<main>
{banner}
{chapters_nav}
{body}
{pager}
</main>
<footer class="site">
  BurrTools user guide{version_footer} — sources: <a href="https://github.com/burr-tools/burr-tools/tree/{git_ref}/doc/guide">Markdown</a>
</footer>
</body>
</html>
'''


def load_chapters():
    chapters = []
    for md in sorted(SRC.glob('*.md')):
        text = md.read_text(encoding='utf8')
        m = re.match(r'---\ntitle: "(.*?)"\nnav_order: (\d+)\n---\n\n(.*)$',
                     text, flags=re.S)
        title, order, body = m.group(1), int(m.group(2)), m.group(3)
        chapters.append({'slug': md.stem, 'title': title,
                         'order': order, 'body': body})
    return sorted(chapters, key=lambda c: c['order'])


def render(chapters):
    for ch in chapters:
        ch['html'] = markdown.markdown(ch['body'], extensions=MD_EXT,
                                       extension_configs=MD_EXT_CONFIGS)
        ch['labels'] = set(re.findall(r'id="([A-Za-z0-9_]+)"', ch['html']))
        ch['labels'] |= set(re.findall(r'<h[1-4][^>]* id="([A-Za-z0-9_]+)"',
                                        ch['html']))
    label_page = {}
    for ch in chapters:
        for lab in ch['labels']:
            label_page[lab] = ch['slug']
    return label_page


def fix_links(html, own_slug, label_page, depth, img_prefix):
    def sub(m):
        lab = m.group(1)
        page = label_page.get(lab)
        if page is None or page == own_slug:
            return f'href="#{lab}"'
        prefix = '../' * depth
        return f'href="{prefix}{page}/#{lab}"'
    html = re.sub(r'href="#([A-Za-z0-9_]+)"', sub, html)
    # images live in guide/img/ next to the .md sources; rebase to page depth
    # (chapter pages sit one level deeper than the all-in-one page)
    html = re.sub(r'src="img/', f'src="{img_prefix}img/', html)
    return html


def chapters_nav(chapters, prefix):
    return ('<nav class="chapters"><b>Guide contents</b><ol>' +
            ''.join(f'<li><a href="{prefix}{c["slug"]}/">{c["title"]}</a></li>'
                    for c in chapters) + '</ol></nav>')


def check_pages(out: Path):
    """Link pass over the generated HTML (replaces the manual check).

    Every ``#anchor`` / ``<page>/#anchor`` href must land on an existing
    ``id``, every ``<img src>`` must resolve to a file, and no stray
    ``**`` may survive outside ``<pre>``/``<code>``. Prints each
    violation and returns the error count; main() fails the build
    when it is not 0.
    """
    import os

    pages = sorted(out.rglob('*.html'))
    ids = {}
    for page in pages:
        text = page.read_text(encoding='utf8')
        ids[page.resolve()] = set(re.findall(r'id="([A-Za-z0-9_]+)"',
                                             text))
    errors = 0

    def err(page, msg):
        nonlocal errors
        errors += 1
        print(f'check: {page.relative_to(out)}: {msg}')

    for page in pages:
        text = page.read_text(encoding='utf8')
        for m in re.finditer(r'href="([^"]+)"', text):
            href = m.group(1)
            if re.match(r'[a-zA-Z][a-zA-Z0-9+.-]*:', href):
                continue  # absolute URI
            path, _, frag = href.partition('#')
            target = page if not path else Path(os.path.normpath(
                page.parent / path))
            if not target.exists():
                err(page, f'broken link target {href!r}')
                continue
            if path and target.is_dir():
                target = target / 'index.html'
            if frag and frag not in ids.get(target.resolve(), set()):
                err(page, f'unknown anchor {href!r}')
        for m in re.finditer(r'<img[^>]*src="([^"]+)"', text):
            src = m.group(1)
            if src.startswith(('http', 'data:')):
                continue
            if not (page.parent / src).exists():
                err(page, f'missing image {src!r}')
        body = re.sub(r'<pre.*?</pre>', '', text, flags=re.S)
        body = re.sub(r'<code.*?</code>', '', body, flags=re.S)
        for m in re.finditer(r'\*\*', body):
            line = body[:m.start()].count('\n') + 1
            err(page, f'stray ** on line {line}')
    print(f'check: {errors} error(s) in {len(pages)} pages')
    return errors


def main():
    parser = argparse.ArgumentParser(
        description='Build the BurrTools HTML user guide from Markdown.')
    parser.add_argument(
        '--out', type=Path, default=DEFAULT_OUT,
        help=f'Output directory (default: {DEFAULT_OUT})')
    parser.add_argument(
        '--depth-to-root', type=int, default=1,
        help='Directory depth from <out> to the site root (1 for /guide/, 2 for /guide/dev/)')
    parser.add_argument(
        '--version', default='',
        help='Optional version label shown in header/footer (e.g. v0.9.0 or dev)')
    parser.add_argument(
        '--git-ref', default='master',
        help='Git ref linked from the footer sources URL (default: master)')
    parser.add_argument(
        '--api-url', default='https://burr-tools.github.io/api/',
        help='URL for the API reference link in the top nav')
    parser.add_argument(
        '--switch-label', default='',
        help='Optional version-switcher link label in the top nav')
    parser.add_argument(
        '--switch-href', default='',
        help='Version-switcher link target relative to <out> (e.g. dev/ or ../)')
    parser.add_argument(
        '--banner-html', default='',
        help='Optional HTML notice banner at top of <main> ({prefix} expands per page depth)')
    parser.add_argument(
        '--no-check', action='store_true',
        help='Skip the post-build link/image self-check')
    parser.add_argument(
        '--check-only', action='store_true',
        help='Only run the link/image self-check on --out without building')
    args = parser.parse_args()
    out = args.out.resolve()

    if args.check_only:
        return 1 if check_pages(out) else 0

    chapters = load_chapters()
    label_page = render(chapters)

    if out != SRC.resolve():
        if out.exists():
            shutil.rmtree(out)
        out.mkdir(parents=True, exist_ok=True)
        shutil.copy2(SRC / 'style.css', out / 'style.css')
        shutil.copytree(SRC / 'img', out / 'img')
    else:
        out.mkdir(parents=True, exist_ok=True)

    nav_top = chapters_nav(chapters, '')
    nav_sub = chapters_nav(chapters, '../')

    version_badge = (f' <span class="version-badge">{args.version}</span>'
                     if args.version else '')
    version_footer = f' ({args.version})' if args.version else ''

    def make_switch(prefix):
        if args.switch_label and args.switch_href:
            return f'<a class="version-switch" href="{prefix}{args.switch_href}">{args.switch_label}</a>'
        return ''

    def make_banner(prefix):
        if args.banner_html:
            return f'<div class="version-banner">{args.banner_html.format(prefix=prefix)}</div>'
        return ''

    root_top = '../' * args.depth_to_root
    root_sub = '../' * (args.depth_to_root + 1)

    # multi-page: <out>/<slug>/index.html
    for i, ch in enumerate(chapters):
        prev = (f'<a href="../{chapters[i-1]["slug"]}/">← {chapters[i-1]["title"]}</a>'
                if i > 0 else '<span></span>')
        nxt = (f'<a href="../{chapters[i+1]["slug"]}/">{chapters[i+1]["title"]} →</a>'
               if i + 1 < len(chapters) else '<span></span>')
        body = fix_links(ch['html'], ch['slug'], label_page, depth=1,
                         img_prefix='../')
        page = TEMPLATE.format(
            title=ch['title'], css_href='../style.css',
            root=root_sub, sitehome='../',
            version_badge=version_badge, version_footer=version_footer,
            switch_link=make_switch('../'), api_url=args.api_url,
            banner=make_banner('../'), git_ref=args.git_ref,
            chapters_nav=nav_sub, body=body,
            pager=f'<nav class="pager">{prev}{nxt}</nav>')
        d = out / ch['slug']
        d.mkdir(exist_ok=True)
        (d / 'index.html').write_text(page, encoding='utf8')

    # all-in-one page at <out>/index.html (keeps the long-standing guide/ URL)
    all_body = ''.join(
        f'<section id="page-{c["slug"]}">'
        + fix_links(c['html'], c['slug'], label_page, depth=0,
                    img_prefix='')
        + '</section>' for c in chapters)
    (out / 'index.html').write_text(
        TEMPLATE.format(
            title='User Guide', css_href='style.css',
            root=root_top, sitehome='index.html',
            version_badge=version_badge, version_footer=version_footer,
            switch_link=make_switch(''), api_url=args.api_url,
            banner=make_banner(''), git_ref=args.git_ref,
            chapters_nav=nav_top, body=all_body, pager=''),
        encoding='utf8')

    n_fig = sum(c['html'].count('<figure') for c in chapters)
    n_img = sum(c['html'].count('<img') for c in chapters)
    print(f'{len(chapters)} chapters, {len(label_page)} anchors, '
          f'{n_fig} figures, {n_img} images -> {out}')

    if args.no_check:
        return 0
    return 1 if check_pages(out) else 0


if __name__ == '__main__':
    sys.exit(main())
