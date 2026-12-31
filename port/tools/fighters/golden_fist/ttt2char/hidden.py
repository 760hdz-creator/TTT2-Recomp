"""The programs that run a game hidden on Linux (tekken7/autodump.py, tekken8/autodump.py): gamescope with the system's
Xwayland, and pactl for a silent sound output. The player's own come first; where a system has none, and its player
cannot install any (SteamOS, Bazzite, Silverblue), the launcher's AppImage brings a gamescope ($TTT2_GAMESCOPE:
tools/linux/importer_tools.sh), and pulse.py does what pactl is asked for.
"""
import os
import shutil
import sys

from . import pulse

XWAYLAND = '/usr/bin/Xwayland'              # where the launcher's gamescope looks when nothing names another place


def bundled():
    """Whether the gamescope to run is the launcher's: the player has none, and it is there."""
    ours = os.environ.get('TTT2_GAMESCOPE')
    return shutil.which('gamescope') is None and bool(ours) and os.access(ours, os.X_OK)


def gamescope():
    """The gamescope to run: its path; None: there is none."""
    return os.environ['TTT2_GAMESCOPE'] if bundled() else shutil.which('gamescope')


def xwayland():
    """The system's Xwayland: its path; None: there is none."""
    return shutil.which('Xwayland') or (XWAYLAND if os.access(XWAYLAND, os.X_OK) else None)


def xwayland_missing():
    """Whether the launcher's gamescope lacks the Xwayland it needs from the system. (A distribution's gamescope comes
    with one, and knows where it is.)"""
    return bundled() and xwayland() is None


def pactl():
    """The command to give pactl's arguments to: a list; None: there is none."""
    own = shutil.which('pactl')
    if own:
        return [own]
    return [sys.executable, os.path.abspath(pulse.__file__)] if pulse.library() else None


def missing(with_sound):
    """What is to be installed before a hidden session can start: a program's name; None: nothing."""
    if gamescope() is None:
        return 'gamescope'
    if xwayland_missing():
        return 'Xwayland'
    return 'pactl' if with_sound and pactl() is None else None


def environment():
    """What the launcher's gamescope needs in its environment: where Xwayland is, when it is not in its usual place."""
    found = xwayland() if bundled() else None
    return {'WLR_XWAYLAND': found} if found and found != XWAYLAND and 'WLR_XWAYLAND' not in os.environ else {}
