#!/usr/bin/env python3
"""The three things the importer asks of PulseAudio's pactl, for a system without it: a silent sound output is made for
a hidden game, found again and taken away.

    pulse.py load-module NAME ARGUMENT...     prints the new module's number
    pulse.py list short modules               a line for each: its number, name and arguments, between tabs
    pulse.py unload-module NUMBER

They are PulseAudio's own requests, sent through its client library, libpulse.so.0, which every desktop with sound has
(programs play through it; PipeWire answers the same requests). pactl comes in a package of its own, which some systems
leave out, and an AppImage that brought one along would have to bring that library and what it needs as well: this asks
the system's. Its output is pactl's, as far as the importer reads it (tekken7/autodump.py's _pactl).

Written for this project (no third-party code).
"""
import ctypes
import sys

LIBRARY = 'libpulse.so.0'
READY, FAILED, TERMINATED = 4, 5, 6         # pa_context_state_t
RUNNING = 0                                 # pa_operation_state_t
INVALID = 0xffffffff                        # PA_INVALID_INDEX: a module that was not loaded


class ModuleInfo(ctypes.Structure):
    """pa_module_info (its first fields)."""
    _fields_ = [('index', ctypes.c_uint32), ('name', ctypes.c_char_p), ('argument', ctypes.c_char_p)]


P, U32, TEXT = ctypes.c_void_p, ctypes.c_uint32, ctypes.c_char_p
ON_MODULE = ctypes.CFUNCTYPE(None, P, ctypes.POINTER(ModuleInfo), ctypes.c_int, P)
ON_INDEX = ctypes.CFUNCTYPE(None, P, U32, P)
ON_SUCCESS = ctypes.CFUNCTYPE(None, P, ctypes.c_int, P)
FUNCTIONS = {                               # the result, the arguments
    'pa_mainloop_new': (P, []), 'pa_mainloop_free': (None, [P]), 'pa_mainloop_get_api': (P, [P]),
    'pa_mainloop_iterate': (ctypes.c_int, [P, ctypes.c_int, P]),
    'pa_context_new': (P, [P, TEXT]), 'pa_context_connect': (ctypes.c_int, [P, TEXT, ctypes.c_int, P]),
    'pa_context_get_state': (ctypes.c_int, [P]), 'pa_context_errno': (ctypes.c_int, [P]),
    'pa_context_disconnect': (None, [P]), 'pa_context_unref': (None, [P]), 'pa_strerror': (TEXT, [ctypes.c_int]),
    'pa_context_get_module_info_list': (P, [P, ON_MODULE, P]),
    'pa_context_load_module': (P, [P, TEXT, TEXT, ON_INDEX, P]),
    'pa_context_unload_module': (P, [P, U32, ON_SUCCESS, P]),
    'pa_operation_get_state': (ctypes.c_int, [P]), 'pa_operation_unref': (None, [P]),
}


def library():
    """The system's libpulse; None where there is none."""
    try:
        found = ctypes.CDLL(LIBRARY)
        for name, (result, arguments) in FUNCTIONS.items():
            function = getattr(found, name)
            function.restype, function.argtypes = result, arguments
        return found
    except (OSError, AttributeError):
        return None


class Server:
    """A connection to the sound server (OSError: why there is none, or why it refused)."""

    def __init__(self):
        self.pa = library()
        if self.pa is None:
            raise OSError('there is no %s' % LIBRARY)
        self.loop = self.pa.pa_mainloop_new()
        self.context = self.pa.pa_context_new(self.pa.pa_mainloop_get_api(self.loop), b'Golden Fist Launcher')
        if self.pa.pa_context_connect(self.context, None, 0, None) < 0:
            self.fail()
        while self.pa.pa_context_get_state(self.context) != READY:
            if self.pa.pa_context_get_state(self.context) in (FAILED, TERMINATED):
                self.fail()
            self.step()

    def fail(self):
        raise OSError((self.pa.pa_strerror(self.pa.pa_context_errno(self.context)) or b'?').decode())

    def step(self):
        if self.pa.pa_mainloop_iterate(self.loop, 1, None) < 0:
            raise OSError('the connection to the sound server ended')

    def ask(self, request, *arguments):
        """Sends a request and waits until its answer has come (the callback among its arguments has it)."""
        operation = request(self.context, *arguments, None)
        if not operation:
            self.fail()
        while self.pa.pa_operation_get_state(operation) == RUNNING:
            self.step()
        self.pa.pa_operation_unref(operation)

    def close(self):
        self.pa.pa_context_disconnect(self.context)
        self.pa.pa_context_unref(self.context)
        self.pa.pa_mainloop_free(self.loop)

    def modules(self):
        """[(number, name, arguments)] of the modules loaded."""
        found = []

        def on_module(_, info, end, __):
            if not end:
                found.append((info.contents.index, (info.contents.name or b'').decode(errors='replace'),
                              (info.contents.argument or b'').decode(errors='replace')))
        self.ask(self.pa.pa_context_get_module_info_list, ON_MODULE(on_module))
        return found

    def load(self, name, arguments):
        """Loads a module -> its number."""
        got = []
        self.ask(self.pa.pa_context_load_module, name.encode(), arguments.encode(),
                 ON_INDEX(lambda _, index, __: got.append(index)))
        if not got or got[0] == INVALID:
            self.fail()
        return got[0]

    def unload(self, number):
        got = []
        self.ask(self.pa.pa_context_unload_module, number, ON_SUCCESS(lambda _, success, __: got.append(success)))
        if not got or not got[0]:
            self.fail()


def main(words):
    try:
        if words[:1] == ['load-module'] and len(words) > 1:
            do = lambda server: print(server.load(words[1], ' '.join(words[2:])))
        elif words == ['list', 'short', 'modules']:
            do = lambda server: [print('%d\t%s\t%s\t' % module) for module in server.modules()]
        elif words[:1] == ['unload-module'] and len(words) == 2 and words[1].isdigit():
            do = lambda server: server.unload(int(words[1]))
        else:
            return __doc__
        server = Server()
        try:
            do(server)
        finally:
            server.close()
    except OSError as error:
        return 'pulse.py: %s' % error


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
