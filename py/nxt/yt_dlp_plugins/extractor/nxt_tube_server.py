# NXT Retro Tube helper: keeps one yt-dlp process alive and answers requests
# on stdin/stdout, so Python start-up and YouTube set-up are paid only once.
# Request (one JSON per line):  {"op": "resolve"|"search"|"channel"|"ping", ...}
# Reply (one line):             @@NXT {"ok": true, "data": {...}} | {"ok": false, "error": "..."}
# SPDX-License-Identifier: GPL-3.0-only
import json
import re
import os
import sys
import time

from yt_dlp.extractor.common import InfoExtractor
from yt_dlp.utils import ExtractorError

FORMAT_KEYS = ('format_id', 'url', 'protocol', 'vcodec', 'acodec', 'height', 'width', 'fps', 'tbr', 'abr',
               'filesize', 'filesize_approx', 'format_note', 'language', 'http_headers', 'ext', 'available_at')
ENTRY_KEYS = ('id', 'title', 'channel', 'uploader', 'channel_id', 'uploader_id', 'duration', 'view_count',
              'live_status', 'is_live', '_type', 'ie_key')
INFO_KEYS = ENTRY_KEYS + ('like_count', 'upload_date', 'description', 'http_headers')


def _reply(obj):
    data = ('@@NXT ' + json.dumps(obj, ensure_ascii=True, separators=(',', ':')) + '\n').encode()
    view = memoryview(data)
    while view:
        n = os.write(1, view)
        view = view[n:]


class _WarnLog:
    """yt-dlp logger that keeps the warnings (--no-warnings hides them from the screen, not from a logger),
    so an empty answer can say why: bot check, JS challenge not solved, PO token..."""
    def __init__(self):
        self.lines = []

    def debug(self, msg):
        pass

    def info(self, msg):
        pass

    def warning(self, msg):
        self.lines.append(str(msg))

    def error(self, msg):
        self.lines.append(str(msg))

    def reason(self):
        keys = ('Sign in', 'bot', 'challenge', 'JavaScript', 'JS runtime', 'deno', 'Deno', 'PO Token', 'po_token',
                'formats', 'unavailable', 'Requested format', 'HTTP Error', 'nsig', 'signature')
        hits = [l for l in self.lines if any(k in l for k in keys)] or self.lines
        if not hits:
            return ''
        return re.sub(r'\s+', ' ', re.sub(r'^(WARNING|ERROR):\s*', '', hits[-1]))[:220]


class NxtTubeServerIE(InfoExtractor):
    IE_NAME = 'nxttube'
    IE_DESC = False
    _VALID_URL = r'nxttube:(?P<id>serve)'

    def _run(self, ydl, url, params):
        params = dict(params, ignoreerrors=False)
        saved = {k: ydl.params.get(k) for k in params}
        ydl.params.update(params)
        try:
            return ydl.sanitize_info(ydl.extract_info(url, download=False))
        finally:
            ydl.params.update(saved)

    def _resolve(self, ydl, vid, clients, visitor=None, budget=0):
        url = 'https://www.youtube.com/watch?v=' + vid
        last = None
        start = time.time()
        for n, client in enumerate(clients):
            if budget and n and time.time() - start > budget:
                sys.stderr.write('budget of %ds spent, %d clients left\n' % (budget, len(clients) - n))
                break
            # visionos: no JS player, no PO token. Without a visitor id YouTube asks to sign in,
            # so either pass the app's visitor id or let yt-dlp read it from the watch page.
            if client == 'visionos' and visitor:
                args = {'youtube': {'player_client': ['visionos'], 'player_skip': ['webpage', 'configs'], 'visitor_data': [visitor]}}
            elif client == 'visionos':
                continue
            elif client == 'visionos-page':
                args = {'youtube': {'player_client': ['visionos'], 'player_skip': ['configs']}}
            elif client == 'default':
                args = {}
            else:
                # TV / embedded / Safari clients: they work for "made for kids" videos (cartoons)
                # that visionOS refuses; they need the JS player, solved with Deno
                args = {'youtube': {'player_client': [client]}}
            t0 = time.time()
            warn = _WarnLog()
            try:
                info = self._run(ydl, url, {'extractor_args': args, 'noplaylist': True, 'extract_flat': False,
                                           'format': 'bv*+ba/b', 'ignore_no_formats_error': True, 'logger': warn})
            except Exception as e:  # try the next client
                last = e
                sys.stderr.write('client %s failed after %.1fs: %s\n' % (client, time.time() - t0, e))
                continue
            formats = [f for f in info.get('formats') or [] if f.get('url')]
            sys.stderr.write('client %s: %d formats in %.1fs\n' % (client, len(formats), time.time() - t0))
            for line in warn.lines[-6:]:
                sys.stderr.write('  %s\n' % line[:300])
            if formats:
                out = {k: info.get(k) for k in INFO_KEYS if info.get(k) is not None}
                if out.get('description'):
                    out['description'] = out['description'][:600]
                out['formats'] = [{k: f.get(k) for k in FORMAT_KEYS if f.get(k) is not None} for f in formats]
                out['nxt_captions'] = self._captions(info)
                out['nxt_client'] = client
                return out
            why = warn.reason()
            last = ExtractorError((info.get('_nxt_error') or 'No playable formats') + (' · ' + why if why else ''), expected=True)
        raise last or ExtractorError('No playable formats', expected=True)

    @staticmethod
    def _captions(info):
        # original-language tracks only (json3); the app adds &tlang=<lang> for YouTube's translation
        def json3(lst):
            for f in lst or []:
                if f.get('ext') == 'json3' and f.get('url'):
                    return f['url']
            return None
        out = []
        for lang, lst in (info.get('subtitles') or {}).items():
            url = json3(lst)
            if url and lang != 'live_chat':
                out.append({'lang': lang, 'name': (lst[0].get('name') or lang), 'url': url, 'asr': False, 'translatable': True})
        auto = info.get('automatic_captions') or {}
        origs = [k for k in auto if k.endswith('-orig')]
        if not origs:   # no translation list (webpage skipped): the untranslated tracks
            origs = [k for k in auto if (json3(auto[k]) or '').find('tlang=') < 0]
        for key in origs:
            url = json3(auto[key])
            if url:
                lang = key[:-5] if key.endswith('-orig') else key
                out.append({'lang': lang, 'name': (auto[key][0].get('name') or lang), 'url': url, 'asr': True, 'translatable': True})
        return out[:16]

    def _fetch(self, ydl, url):
        from yt_dlp.networking import Request
        try:
            from yt_dlp.networking.impersonate import ImpersonateTarget
            resp = ydl.urlopen(Request(url, extensions={'impersonate': ImpersonateTarget()}))
        except Exception:
            resp = ydl.urlopen(Request(url))
        return {'text': resp.read().decode('utf-8', 'replace')}

    def _list(self, ydl, url, count, start=0, playlists=False):
        info = self._run(ydl, url, {'extract_flat': 'in_playlist', 'playliststart': start + 1, 'playlistend': start + count,
                                   'extractor_args': {}, 'noplaylist': False})
        entries = []
        for e in info.get('entries') or []:
            if e:
                d = {k: e.get(k) for k in ENTRY_KEYS if e.get(k) is not None}
                if playlists:      # a channel's playlists tab: the cover is a frame of one of its videos
                    d['pl'] = True
                    for t in e.get('thumbnails') or []:
                        m = re.search(r'/vi(?:_webp)?/([0-9A-Za-z_-]{11})/', (t or {}).get('url') or '')
                        if m:
                            d['thumb_id'] = m.group(1)
                            break
                entries.append(d)
        return {'entries': entries}

    def _real_extract(self, url):
        ydl = self._downloader
        _reply({'ok': True, 'ready': True, 'pid': os.getpid()})
        stdin = sys.stdin.buffer
        while True:
            line = stdin.readline()
            if not line:
                sys.stderr.flush()
                os._exit(0)
            line = line.strip()
            if not line:
                continue
            try:
                req = json.loads(line)
                op = req.get('op')
                if op == 'resolve':
                    data = self._resolve(ydl, req['id'], req.get('clients') or ['visionos', 'default', 'tv_samsung', 'web_embedded', 'tv', 'visionos-page'], req.get('visitor_data'), int(req.get('budget') or 0))
                elif op == 'search':
                    n, start = int(req.get('n') or 24), int(req.get('start') or 0)
                    data = self._list(ydl, '%s%d:%s' % ('ytsearchdate' if req.get('newest') else 'ytsearch', start + n, req['q']), n, start)
                elif op == 'channel':
                    n, start = int(req.get('n') or 30), int(req.get('start') or 0)
                    cid = req['id']
                    if cid.startswith('PL:'):          # the videos of one playlist, in its own order
                        data = self._list(ydl, 'https://www.youtube.com/playlist?list=%s' % cid[3:], n, start)
                    elif cid.endswith('/playlists'):   # the playlists a channel made
                        data = self._list(ydl, 'https://www.youtube.com/channel/%s' % cid, n, start, playlists=True)
                    else:
                        data = self._list(ydl, 'https://www.youtube.com/channel/%s/videos' % cid, n, start)
                elif op == 'fetch':
                    data = self._fetch(ydl, req['url'])
                elif op == 'ping':
                    data = {'pong': True}
                else:
                    raise Exception('unknown op')
                _reply({'ok': True, 'data': data})
            except BaseException as e:  # keep serving
                if isinstance(e, (KeyboardInterrupt, SystemExit)):
                    os._exit(0)
                msg = str(e) or e.__class__.__name__
                try:
                    from yt_dlp.utils import YoutubeDLError
                    if not isinstance(e, YoutubeDLError):   # a Python error, not YouTube saying no: the app counts these
                        msg = 'NXT-BUG %s: %s' % (e.__class__.__name__, msg)
                except Exception:
                    pass
                sys.stderr.write('ERROR: %s\n' % msg)
                sys.stderr.flush()
                _reply({'ok': False, 'error': msg[:400]})
