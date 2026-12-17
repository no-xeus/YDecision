"""yda.library.net: the only network code in the asset tools. Standard library only.

USER_AGENT names this software (Poly Haven's API terms ask every caller for a unique name); it carries no personal data.
get_json(url) / download(url, dst, size=None, md5=None) retry transient failures with backoff, honour Retry-After on
429 and 503, check length and MD5 where the provider gives them, and write atomically, so an interrupted download
never leaves a file that looks complete. YD_OFFLINE=1 refuses every request (NetError code OFFLINE): builds then use
the store alone, and tests use the fixture provider.
"""
import hashlib, json, os, time, urllib.error, urllib.parse, urllib.request

USER_AGENT = 'YDecision-yd-asset/1.0 (local game asset authoring tool)'
TIMEOUT = 30


class NetError(RuntimeError):
    def __init__(self, code, msg, url=None):
        super().__init__('%s: %s%s' % (code, msg, ' (%s)' % url if url else ''))
        self.code, self.url = code, url


def offline(): return os.environ.get('YD_OFFLINE', '').lower() in ('1', 'true', 'yes', 'on')


def _open(url, tries=4):
    if offline() and not url.startswith('file://'): raise NetError('OFFLINE', 'network use is off (YD_OFFLINE)', url)
    delay = 1.0
    for attempt in range(tries):
        try:
            return urllib.request.urlopen(urllib.request.Request(url, headers={'User-Agent': USER_AGENT}), timeout=TIMEOUT)
        except urllib.error.HTTPError as e:
            if e.code in (429, 502, 503, 504) and attempt + 1 < tries:
                ra = e.headers.get('Retry-After')
                time.sleep(min(float(ra) if ra and ra.isdigit() else delay, 60)); delay *= 2
                continue
            raise NetError('HTTP_%d' % e.code, 'the provider refused the request', url)
        except (urllib.error.URLError, TimeoutError, ConnectionError) as e:
            if attempt + 1 < tries:
                time.sleep(delay); delay *= 2
                continue
            raise NetError('UNREACHABLE', str(getattr(e, 'reason', e)), url)


def get_json(url):
    with _open(url) as r:
        body = r.read()
    try:
        return json.loads(body)
    except ValueError:
        raise NetError('BAD_RESPONSE', 'not JSON (%d bytes)' % len(body), url)


def download(url, dst, size=None, md5=None):
    """-> bytes written. Raises NetError INCOMPLETE or CHECKSUM and leaves nothing at dst on failure."""
    tmp = dst + '.part'
    for attempt in range(3):
        h = hashlib.md5(); n = 0
        with _open(url) as r, open(tmp, 'wb') as f:
            for b in iter(lambda: r.read(1 << 20), b''):
                f.write(b); h.update(b); n += len(b)
        if size is not None and n != int(size):
            err = NetError('INCOMPLETE', '%d of %d bytes' % (n, size), url)
        elif md5 and h.hexdigest() != md5:
            err = NetError('CHECKSUM', 'md5 %s, provider says %s' % (h.hexdigest(), md5), url)
        else:
            os.replace(tmp, dst)
            return n
        if attempt == 2:
            os.remove(tmp)
            raise err
