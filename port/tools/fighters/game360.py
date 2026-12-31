"""The player's Xbox 360 copy of Tekken Tag Tournament 2 in the form the character converter reads.

The converter (ttt2char, from Petexy's Golden-Fist-Launcher, MIT) was written for the Wii U release. Nearly every file it needs
is in the 360 release too, with the texture words in another byte order, other sampler numbers and the vertex colours reversed;
the tables it reads from the executable are the same, at other addresses. use(folder) puts these classes in place of its own."""
import collections, os, pkgutil, re, struct, subprocess, sys, tempfile
import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', 'wiiu_costumes'))
import import_wiiu
import bxmlw
from import_wiiu import conv

BASE = 0x82000000
XMA_START = 576                 # samples the decoder gives before a sound begins
# the converter's module, its name for the table, our address
TABLES = (('convert.art', 'COSTUME_PREVIEWS', 0x8200C7D0), ('convert.voice', 'CODES', 0x82DD1CC8),
          ('convert.voice', 'VOICE_LISTS', 0x82DE86F8), ('convert.voice', 'SOUND_TABLE', 0x82DE8C28),
          ('convert.sounds', 'CODES', 0x82DD1CC8), ('convert.sounds', 'ITEM_SOUNDS', 0x82DE75D0))
PORTRAITS = {0x10529004: 0x820CD408, 0x10529008: 0x820CD40C, 0x105291DC: 0x820CD5E0, 0x105293B4: 0x820CD7B8, 0x1052958C: 0x820CD990}

# material values: ours -> the Wii U's. Where two of theirs became one of ours, the smaller one stands for both.
BACK = collections.defaultdict(dict)
for (j, theirs), ours in sorted(conv.MJ.items(), reverse=True):
    BACK[j][ours] = theirs


def texture_file(d):
    """NTXR -> NTP3: the 16-bit words of the pixels in the other byte order"""
    b = bytearray(d)
    b[:4] = b'NTP3'
    at = 16
    for _ in range(struct.unpack_from('>H', d, 6)[0]):
        total, _, size, head = struct.unpack_from('>IIIH', d, at)
        p = at + head
        b[p:p + size // 2 * 2] = np.frombuffer(d[p:p + size // 2 * 2], np.uint8).reshape(-1, 2)[:, ::-1].tobytes()
        if b[at + 19] == 0x13:
            b[at + 19] = 2
        at += total
    return bytes(b)


def container(d):
    """a counted list of texture files (the big portraits)"""
    b = bytearray(d)
    for i in range(struct.unpack_from('>I', d)[0]):
        at, size = struct.unpack_from('>II', d, 4 + 8 * i)
        if d[at:at + 4] == b'NTXR':
            b[at:at + size] = texture_file(d[at:at + size])
    return bytes(b)


def model_file(d):
    """NDXR -> NDP3"""
    b = bytearray(d)
    b[:4] = b'NDP3'

    def back(p, j):
        v, = struct.unpack_from('>H', d, p)
        if v in BACK[j]:
            struct.pack_into('>H', b, p, BACK[j][v])
    for m in conv.mats(d):
        for j in range(100, 116):
            back(m + (j - 100) * 2, j)
        for k in range(struct.unpack_from('>H', d, m + 0xA)[0]):
            for j in range(4, 12):
                back(m + 0x20 + k * 0x18 + j * 2, j)
    conv.colours(d, b)
    return bytes(b)


def item_table(d, old='cp932', new='utf-8'):
    """a binary XML table with its texts in the other encoding: ours are cp932, the Wii U's UTF-8"""
    head, nodes, attrs, pool, gap = bxmlw.read(d)
    texts, at = bytearray(), {}

    def moved(o):
        if o not in at:
            at[o] = len(texts)
            texts.extend(pool[o:pool.index(b'\0', o)].decode(old).encode(new) + b'\0')
        return at[o]
    nodes = [[moved(n[0])] + n[1:] for n in nodes]
    attrs = [(moved(a), moved(b)) for a, b in attrs]
    texts.extend(bytes(-len(texts) % 16))
    return bxmlw.write(head, nodes, attrs, bytes(texts), gap)


FORMS = {b'NTXR': texture_file, b'NDXR': model_file, b'BXML': item_table}


def wiiu_form(d):
    return FORMS.get(bytes(d[:4]), bytes)(d)


# The Wii U has more customize parts than ours, so a part's number, and with it its key, can be another part's there. The keys
# our item tables give are right; these are the ones written in the converter: the Wii U's -> the same file's in ours.
PART_KEYS = {0x285AE2C4: 0x2300EDEF, 0x900FD8C4: 0x6B1F8168, 0xAD9B60F0: 0x2557DB4E}

SPRING_TEMPLATE = (0x66C4E6AD, 9)            # Lars's coat tails' springs (convert/cloth.py TEMPLATE): part 8 there


def _our_keys(value):
    if isinstance(value, dict):
        return {_our_keys(k): _our_keys(v) for k, v in value.items()}
    if type(value) in (tuple, list, set, frozenset):
        return type(value)(_our_keys(v) for v in value)
    return PART_KEYS.get(value, value) if type(value) is int else value


# Most tones whose audio is XMA have these flags and, before its format, {1.0, 0, 1}; the format's third number is the size of
# the audio's data as 16-bit samples per channel, not the number of samples. bank_form() writes the number of samples there,
# which tells bank_back() the tones it has to turn back.
XMA_FLAGS, XMA_EXTRA, ENDS = 0x68, struct.pack('<fII', 1, 0, 1), b'\xff\xff\xff\xff'


def _setting(t):
    """where a tone's effect setting is: the last value before the ENDS in front of its format"""
    at = bytes(t).rindex(ENDS)
    while t[at:at + 4] == ENDS:
        at -= 4
    return at


def _is_xma(audio):
    return bool(audio) and audio[:4] == b'RIFF' and audio[20:22] == b'\x66\x01'


def bank_form(d):
    """our sound bank with its tones laid out as the Wii U's; the audio stays XMA"""
    from ttt2char.ttt2 import nus3bank
    bank = nus3bank.Bank(d)
    for t, audio in zip(bank.tones, bank.audio):
        if bank._fields(t) is None:
            continue
        s = _setting(t)
        v, = struct.unpack_from('<I', t, s)
        if 28 <= v < 0xFF:                     # (the Wii U's list of effect settings has one more before 29)
            struct.pack_into('<I', t, s, v + 1)
        if not _is_xma(audio):
            continue
        at = bytes(t).rindex(ENDS) + 4
        if not t[7] & XMA_FLAGS:
            continue
        if t[7] & XMA_FLAGS != XMA_FLAGS or t[at:at + 12] != XMA_EXTRA:
            raise ValueError('a tone of an unknown form')
        del t[at:at + 12]
        t[7] &= ~XMA_FLAGS & 0xFF
        struct.pack_into('<I', t, at + 8, struct.unpack_from('<I', audio, 56)[0])
    return bank.write()


def bank_back(d):
    """a bank in the Wii U's layout as our game reads it: XMA tones get their own fields again, new ones are 16-bit PCM"""
    from ttt2char.ttt2 import nus3bank
    bank = nus3bank.Bank(d)
    for t, audio in zip(bank.tones, bank.audio):
        if bank._fields(t) is None:
            continue
        s = _setting(t)
        v, = struct.unpack_from('<I', t, s)
        if 29 <= v < 0x100:
            struct.pack_into('<I', t, s, v - 1)
        if audio and audio[:4] != b'RIFF':
            raise ValueError('audio of the Wii U in a bank for the 360')
        if not _is_xma(audio):
            continue
        at = bytes(t).rindex(ENDS) + 4
        channels, samples = struct.unpack_from('<II', t, at + 4)
        if samples != struct.unpack_from('<I', audio, 56)[0]:
            continue
        data = audio.index(b'data', 12)
        struct.pack_into('<I', t, at + 8, struct.unpack_from('<I', audio, data + 4)[0] // (2 * channels))
        t[at:at] = XMA_EXTRA
        t[7] |= XMA_FLAGS
    return bank.write()


def sound(audio):
    """one of our game's sounds (XMA2 in a RIFF file) -> (rate, its channels' samples), as the converter reads the Wii U's"""
    import numpy as np
    with tempfile.TemporaryDirectory() as folder:
        a, b = os.path.join(folder, 'a'), os.path.join(folder, 'b')
        with open(a, 'wb') as f:
            f.write(audio)
        subprocess.run([os.path.join(HERE, 'native', 'xma.exe'), a, b], check=True, creationflags=0x08000000, stdin=subprocess.DEVNULL)
        with open(b, 'rb') as f:
            samples = np.frombuffer(f.read(), '<i2')
    channels, rate = struct.unpack_from('<HI', audio, 22)
    count, = struct.unpack_from('<I', audio, 56)
    return rate, list(samples.reshape(-1, channels).T[:, XMA_START:XMA_START + count])


def use(game):
    """The converter reads the 360 game in the folder `game` from now on. Call after ttt2char can be imported."""
    import importlib
    from ttt2char import importer
    from ttt2char.convert import art, cloth, wardrobe
    from ttt2char.ttt2 import archive, dsp

    if not hasattr(dsp, 'read_wiiu'):
        dsp.read_wiiu = dsp.read_idsp
        dsp.read_idsp = lambda d: sound(d) if d[:4] == b'RIFF' else dsp.read_wiiu(d)

    class Archives(archive.Archives):
        """our data archives: nrfo.bin has their indices, one after the other for the files there are; entries are plain"""
        def __init__(self, _=None):
            d = open(os.path.join(game, 'nrfo.bin'), 'rb').read()
            files = sorted(f[:-4] for f in os.listdir(game) if re.fullmatch(r'data\d{3}\.bin', f))
            count, = struct.unpack_from('>I', d)
            if count != len(files):
                raise ValueError('%d data files, but indices for %d' % (len(files), count))
            self.hdd, self.indices, self.where, self._files = game, {}, {}, {}
            for i, name in enumerate(files):
                at, size = struct.unpack_from('>II', d, 4 + 8 * i)
                self.indices[name] = archive.parse_index(d[at:at + size])
                for j, e in enumerate(self.indices[name]):
                    self.where[e[0]] = (name, j)
            # the title update's files go before the disc's (as they were before anything of ours was added to them)
            self.update = os.path.join(game, 'update', 'data100')
            self.kept = '.before-wiiu' if os.path.exists(self.update + '.ofs.before-wiiu') else ''
            if os.path.exists(self.update + '.ofs' + self.kept):
                with open(self.update + '.ofs' + self.kept, 'rb') as f:
                    self.indices['update'] = archive.parse_index(f.read())
                for j, e in enumerate(self.indices['update']):
                    self.where[e[0]] = ('update', j)

        def _bin(self, name):
            if name == 'update' and name not in self._files:
                self._files[name] = open(self.update + '.bin' + self.kept, 'rb')
            return super()._bin(name)

        def disc(self, key):
            """the file as our game has it"""
            return super().raw(key)

        def raw(self, key):
            d = self.disc(key)
            return bank_form(d) if d[:4] == b'NUS3' else d

        def entry(self, name, index):
            return wiiu_form(self.stored(name, index))

        def read(self, key):
            d = self.entry(*self.where[key]) if key != wardrobe.SALE_KEY else self.stored(*self.where[key])
            return container(d) if key == art.PORTRAITS else d     # (the shop list's texts are UTF-8 already)

    class Image:
        """our executable, as it lies in memory"""
        def __init__(self):
            self.data = open(os.path.join(game, 'tekken.img'), 'rb').read()

        def read(self, address, n):
            if not BASE <= address <= address + n <= BASE + len(self.data):
                raise KeyError('%#x is not in the executable' % address)
            return self.data[address - BASE:address - BASE + n]

        def u32(self, address):
            return struct.unpack('>I', self.read(address, 4))[0]

    importer._archives, importer._rpx = Archives, lambda _: Image()
    importer.ttt2_folder = lambda _: game
    for module, name, address in TABLES:
        m = importlib.import_module('ttt2char.' + module)
        assert hasattr(m, name), name
        setattr(m, name, address)
    for package in ('characters', 'convert'):
        folder = importlib.import_module('ttt2char.' + package)
        for found in pkgutil.iter_modules(folder.__path__):
            m = importlib.import_module('%s.%s' % (folder.__name__, found.name))
            for name, value in list(vars(m).items()):
                if not name.startswith('__') and type(value) in (int, dict, tuple, list, set, frozenset):
                    new = _our_keys(value)
                    if new != value:
                        setattr(m, name, new)
    cloth.TEMPLATE = SPRING_TEMPLATE
    art.PORTRAIT_FILES = [(f, PORTRAITS.get(t, t), mirrored) for f, t, mirrored in art.PORTRAIT_FILES]
    return Archives, Image
