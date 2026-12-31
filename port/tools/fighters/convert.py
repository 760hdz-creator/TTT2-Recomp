"""convert.py <fighter> <game> <data folder> [tekken7] [tekken8]: one fighter's pack, made by the converter (golden_fist/) from the
player's own games, in <data>/packs. Started by import_fighters.py, a process for each fighter. Never starts Tekken 7 or 8: their
moves were saved before (session.py), and only then is it known whose DLC the player owns."""
import json, os, runpy, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(HERE, 'golden_fist'), HERE]


def owned(data):
    """{fighter: True or False} as Steam said when the moves were saved"""
    try:
        with open(os.path.join(data, 'owned.json'), encoding='utf-8') as f:
            return json.load(f)
    except OSError:
        return {}


def main(name, game, data, tekken7, tekken8):
    os.environ['TTT2_DATA_DIR'] = data
    import game360, touches
    from ttt2char import characters
    from ttt2char.characters import azazel
    from ttt2char.tekken7 import autodump as dump7, windows as windows7
    from ttt2char.tekken8 import autodump as dump8, windows as windows8

    def never(kind, text):
        def f(*_, **__):
            raise kind(text)
        return f
    for d, w, text in ((dump7, windows7, 'its moves are not saved from Tekken 7'), (dump8, windows8, 'its moves are not saved from Tekken 8')):
        d.dump = d.owned_dlc = w.Session = never(d.DumpError, text)
    dump7.session = dump7.dump
    said = owned(data)
    ids = {getattr(characters.definition(n), 'TEKKEN7_ID', None): n for n in characters.CHARACTERS}
    dump7.unowned = lambda fighters, cache=None: {i: 'its DLC is not owned' for i in fighters if i in dump7.DLC and not said.get(ids.get(i))}
    game360.use(game)
    # The converter's own port turns an effect thrown with a rising projectile by 90 degrees as the game runs, and converts some
    # turned back for it. Ours turns nothing, so they stay as Tekken 8 has them: the pillar (30) and the vertical vortex (21).
    azazel.TEKKEN8_EFFECT_TUNE['pitched'] = {}
    azazel.TEKKEN8_EFFECT_TUNE['offset'].pop(21, None)
    packs, d = os.path.join(data, 'packs'), characters.definition(name)
    making = os.path.join(packs, 'making-' + name)
    sys.argv = ['import_character.py', name, '--game', game, '--out', making, '--no-shared', '--progress']
    for option, value in (('--tekken7', tekken7), ('--tekken8', tekken8)):
        if value:
            sys.argv += [option, value]
    runpy.run_path(os.path.join(HERE, 'golden_fist', 'import_character.py'), run_name='__main__')
    folder = os.path.join(making, d.CODE)
    with open(os.path.join(folder, 'character.ini'), encoding='utf-8') as f:
        if 'stand_in' in f.read():
            sys.exit('its own moves are not saved')

    def store():
        from ttt2char.tekken8.store import Store
        return Store(tekken8)

    def paks():
        from ttt2char import importer
        from ttt2char.tekken7.pak import Paks
        return Paks(importer.tekken7_paks(tekken7), saved=dump7.FILES)
    touches.touch(folder, d.CODE, store, paks, dump8.MOVESETS)


if __name__ == '__main__':
    main(*sys.argv[1:4], *[x or None for x in (sys.argv[4:] + ['', ''])[:2]])
