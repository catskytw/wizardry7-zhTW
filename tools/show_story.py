"""Print every translated story piece next to the English it stands for, read from your own copy of the game.

usage: python tools/show_story.py <game folder> > story_review.tsv
The output contains the game's script: keep it to yourself and do not commit it.
"""
import os
import re
import string
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ALNUM = set(string.ascii_letters + string.digits)


def messages(folder):
    """{id: text} from MSG.HDR, MSG.DBS and the Huffman tree in MISC.HDR."""
    hdr, dbs, huf = (open(os.path.join(folder, n), 'rb').read() for n in ('MSG.HDR', 'MSG.DBS', 'MISC.HDR'))
    tree = struct.unpack('<%dh' % (len(huf) // 2), huf)
    out = {}
    for i in range(struct.unpack_from('<H', hdr)[0]):
        mid, off, more, block = struct.unpack_from('<HHBB', hdr, 2 + i * 6)
        p = block * 1024 + off
        for k in range(more + 1):
            total, n = dbs[p], dbs[p + 1]
            s, node = bytearray(), 0
            for b in dbs[p + 2:p + 1 + total]:
                for bit in range(7, -1, -1):
                    c = tree[node * 2 + (b >> bit & 1)]
                    if c < 0:
                        node = -c
                    elif len(s) < n:
                        s.append(c & 0xFF)
                        node = 0
            out[mid + k] = s.decode('latin-1')
            p += 1 + total
    return out


def english(msg, ref):
    parts, slots = [], 0
    for span in ref.lstrip('=').split('+'):          # "=": a name that goes into a slot
        if span == '*':                              # a slot the game fills in while running
            slots += 1
            parts.append(f'{{{slots}}}')
            continue
        mid, first, count = (int(x) for x in span.split(':'))
        at = [i for i, c in enumerate(msg[mid]) if c in ALNUM][first:first + count]
        stop = r'[^A-Za-z0-9~&^$#]*' if '*' in ref else r'[^A-Za-z0-9~&]*'     # not the game's own slot mark
        tail = re.match(stop, msg[mid][at[-1] + 1:]).group()
        text = re.sub(r'~.', '', msg[mid][at[0]:at[-1] + 1] + tail, flags=re.S)
        parts.append(''.join(c for c in text.replace('_', ' ').replace('&', ' ') if c >= ' ' and c not in '@|]'))
    return ' '.join(' '.join(parts).split())


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    sys.stdout.reconfigure(encoding='utf-8')
    msg = messages(sys.argv[1])
    with open(os.path.join(ROOT, 'data', 'story.idx'), encoding='utf-8') as f:
        for line in f:
            ref, tab, zh = line.rstrip('\n').partition('\t')
            if tab and not ref.startswith('#'):
                print(f'{ref}\t{english(msg, ref)}\t{zh}')


if __name__ == '__main__':
    main()
