"""Update check against GitHub Releases. Reads only; never downloads or installs.

Channels nest: stable releases only; beta adds beta/rc pre-releases; alpha adds
alpha pre-releases; preview adds technical previews. "auto" follows the channel of
the running version (development and CI builds follow preview). Updating keeps user data: packages store it outside themselves.
"""
import argparse
import json
from pathlib import Path
import re
import sys
import urllib.request

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
import compute_version  # noqa: E402
REPOSITORY = 'fabegalo/ps3-native'
STAGES = {'dev': -2, 'ci': -2, 'preview': -1, 'alpha': 0, 'beta': 1, 'rc': 2, None: 3}
PATTERN = re.compile(r'v?(\d+)\.(\d+)\.(\d+)(?:-(preview|alpha|beta|rc|ci)\.(\d+)|-(dev))?')


def parse(text):
    match = PATTERN.fullmatch(text.strip())
    if not match:
        return None
    major, minor, patch, stage, number, dev = match.groups()
    return (int(major), int(minor), int(patch), STAGES[stage or dev], int(number or 0))


def channel(version):
    stage = parse(version)[3]
    return {3: 'stable', 0: 'alpha', -1: 'preview', -2: 'preview'}.get(stage, 'beta')


def allowed(version, wanted):
    return parse(version)[3] >= {'stable': 3, 'beta': 1, 'alpha': 0, 'preview': -1}[wanted]


def newest(releases, current, wanted):
    """The newest published release of the channel, and whether it is newer than current."""
    best = None
    for release in releases:
        tag = release.get('tag_name', '')
        if release.get('draft') or parse(tag) is None or not allowed(tag, wanted):
            continue
        if best is None or parse(tag) > parse(best['tag_name']):
            best = release
    if best is None:
        return None, False
    version = best['tag_name'].removeprefix('v')
    latest = dict(version=version, channel=channel(version), url=best.get('html_url', ''),
                  published_at=best.get('published_at', ''))
    return latest, parse(version) > parse(current)


def fetch():
    request = urllib.request.Request('https://api.github.com/repos/' + REPOSITORY + '/releases?per_page=50',
                                     headers={'Accept': 'application/vnd.github+json', 'User-Agent': 'ps3-native-update-check'})
    with urllib.request.urlopen(request, timeout=20) as response:
        if response.length is not None and response.length > 4 * 1024 * 1024:
            raise ValueError('release list too large')
        return json.loads(response.read(4 * 1024 * 1024 + 1))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--channel', choices=['auto', 'stable', 'beta', 'alpha', 'preview'], default='auto')
    parser.add_argument('--releases-json', type=Path, help='offline release list (tests)')
    args = parser.parse_args()
    current = compute_version.current(ROOT)
    if parse(current) is None:
        raise ValueError('not a release version: ' + current)
    wanted = channel(current) if args.channel == 'auto' else args.channel
    releases = json.loads(args.releases_json.read_text(encoding='utf-8')) if args.releases_json else fetch()
    if not isinstance(releases, list):
        raise ValueError('unexpected release list')
    latest, available = newest(releases, current, wanted)
    print(json.dumps(dict(current=current, channel=wanted, latest=latest, update_available=available,
                          releases_url='https://github.com/' + REPOSITORY + '/releases')))
    return 0


if __name__ == '__main__':
    try:
        sys.exit(main())
    except (OSError, ValueError) as error:
        print(json.dumps(dict(error=str(error))))
        sys.exit(1)
