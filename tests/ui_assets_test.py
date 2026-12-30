"""Validate the M5GFX VLW glyph tables and constrained label widths."""
from pathlib import Path
import struct
import unittest

ROOT = Path(__file__).resolve().parents[1]


def read_font(size):
    data = (ROOT / f'assets/ui{size}.vlw').read_bytes()
    count, _, pixels, _, _, _ = struct.unpack_from('>6I', data)
    assert pixels == size
    offset = 24 + 28 * count
    glyphs = {}
    for code, h, w, advance, top, left, _ in struct.iter_unpack('>7i', data[24:offset]):
        assert 0 < advance <= 2 * size and 0 <= w <= 2 * size and 0 <= h <= 2 * size
        alpha = data[offset:offset+w*h]
        if not chr(code).isspace():
            assert any(0 < a < 255 for a in alpha), hex(code)
        offset += w*h
        glyphs[chr(code)] = (advance, left, w)
    assert len(glyphs) == count and list(glyphs) == sorted(glyphs)
    assert offset == len(data)
    return glyphs


class UiAssets(unittest.TestCase):
    def test_coverage(self):
        chars = set(map(chr, range(32, 127)))
        for src in ('lighting', 'auto_control', 'environment_control', 'muse_dashboard', 'habits_client'):
            chars.update(c for c in (ROOT / f'src/{src}.cpp').read_text() if ord(c) > 127)
        for size in (12, 16):
            self.assertFalse(chars - read_font(size).keys())

    def test_sizes(self):
        for size, labels in [
            (12, {'自動制御': 64, 'リモコン': 64, '100.0': 34, '点灯中に押す': 184,
                  'スキップ': 51, 'デモ　今日の習慣　1 / 3 済': 240}),
            (16, {'100%': 46, 'Duolingo': 91, 'キャリブレーション': 184,
                  '起床 08:15': 100, 'まだ': 34, '15:00': 50, '現在の時刻に合わせる': 304}),
        ]:
            g = read_font(size)
            for label, limit in labels.items():
                width = max(0, -g[label[0]][1])
                for c in label:
                    advance, left, ink = g[c]
                    self.assertLessEqual(width + left + ink, limit, label)
                    width += advance
                self.assertLessEqual(width, limit, label)


if __name__ == '__main__':
    unittest.main()
