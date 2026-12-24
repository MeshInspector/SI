# Asyncify — SmileInspector

The wasm build turns synchronous-looking C++ into something the browser event loop can
live with. This file is about the one part of it that needs hand maintenance:
`scripts/si_wasm_async_func_list.txt`.

---

## What the list is and why it exists

WebAssembly has one stack and it cannot block. When C++ calls an async browser operation,
Asyncify **unwinds**: every function on the stack saves its locals plus a resume label into
a side buffer and returns, until control reaches JS. When the operation completes, JS
re-enters the module and Asyncify **rewinds**: each function restores its locals and jumps
straight back to the call it was sitting on.

Only a function the compiler instrumented can do that. An uninstrumented function on such a
stack keeps running as if the callee had returned normally, and on rewind it has no saved
frame to restore — corrupted state, or a `unreachable` trap.

Binaryen decides who gets instrumented by walking the call graph from the async imports. Two
settings shape that walk, and we set both (`CMakeLists.txt`, the `MR_DISABLE_EMSCRIPTEN_ASYNCIFY`
block; upstream does the same in `MeshLib/cmake/Modules/EmscriptenHelpers.cmake`):

- `-sASYNCIFY_IGNORE_INDIRECT` — "assume no indirect call is ever on an unwinding stack".
  Without it the walk assumes an indirect call reaches everything and instruments nearly the
  whole program. Measured on Segmentor: **12.5 MB → 17.3 MB wasm (+38%)**, link time 60 s → 101 s.
- `-sASYNCIFY_ADD=@<list>` — the promise above is false wherever a `std::function`, a virtual
  call or a thread body sits on an async stack. Each such place has to be named here by hand.

So the list is not a tuning knob; it is the patch that makes `IGNORE_INDIRECT` safe.
`ASYNCIFY_PROPAGATE_ADD` (on by default) then colours the *callers* of every named function,
so only the function right below the indirect call needs listing.

## Writing an entry

Names come from the wasm **name section**, demangled, and are matched literally:

- whitespace is part of the signature — `foo(char const*, int&)` ≠ `foo(char const *, int &)`;
- `*` matches anywhere in the entry — and a pointer's star counts, see below;
- never guess a name, take it from the binary (recipe below).

**The `[abi:neXXXXXX]` trap.** libc++ stamps an ABI tag into many names and it changes with the
toolchain: emsdk 4.0.10/4.0.19 emit `ne200100`, older ones emitted `ne180100`. An entry pinned to
the old tag silently stops matching. Write `*` in place of the tag.

## Reading the warnings

`warning: Asyncify addlist contained a non-existing function name: X` means the linker could not
find `X`. That is **usually not a bug**: at `-O3` a function that is called from one place gets
inlined, its code moves into the caller's frame, and it stops existing as a name. Nothing is lost
as long as the function that owns the frame is itself instrumented.

Keep such entries anyway — inlining is the compiler's decision, not a guarantee, and the day it
changes the entry has to be spelled correctly to do its job.

**Wildcards and the two kinds of warning.** An entry counts as a pattern if it contains `*` at
all — the star of a pointer type included, so `activatePlugin(MR::RibbonMenuItem*)` is already a
pattern and nobody meant it as one. A miss is then reported as `non-matching pattern`, and as
`non-existing function name` for entries without a star. The binaryen in emsdk 4.0.10 stayed
silent about non-matching patterns (verified with a probe entry); the one in 4.0.19 reports them,
so on the current toolchain a wildcard costs no diagnostic.

## Checking the list — `-sASYNCIFY_ADVISE`

It is a link-only setting, so it needs a relink, not a rebuild (~5 min for SmileInspector,
~1 min for Segmentor's TPSetupWeb). It prints the whole instrumented set with the reason for
each entry:

```
[asyncify] emscripten_sleep is an import that can change the state
[asyncify] main is in the add-list, add
[asyncify] MR::Viewer::draw(bool) can change the state due to MR::Viewer::draw_(bool)
```

Recipe: take the real link command from the build tree, add the flag, send the output elsewhere
so the tree stays intact:

```sh
cd build/wasm-si-x64-mt/Release
ninja -t commands bin/SmileInspector.js | tail -1   # edit: add -sASYNCIFY_ADVISE, change -o
```

Compare the `[asyncify]` lines before and after a list change: entries that *matter* show up as
additions, and nothing should ever disappear.

## Getting a real name out of the binary

The name section holds the demangled names — 14 k functions in TPSetupWeb, 48 k in SmileInspector.
Parse it rather than guessing (a `-g2` build keeps the section; `strings` gives RTTI, not names):

```python
d = open('bin/SmileInspector.wasm', 'rb').read(); p = 8
def uleb(p):
    r = s = 0
    while True:
        b = d[p]; p += 1
        r |= (b & 0x7f) << s
        if not b & 0x80: return r, p
        s += 7
names = []
while p < len(d):
    sid = d[p]; p += 1
    size, p = uleb(p); end = p + size
    if sid == 0:
        n, q = uleb(p)
        if d[q:q+n] == b'name':
            q += n
            while q < end:
                sub = d[q]; q += 1
                sz, q = uleb(q); stop = q + sz
                if sub == 1:
                    cnt, q = uleb(q)
                    for _ in range(cnt):
                        _i, q = uleb(q); ln, q = uleb(q)
                        names.append(d[q:q+ln].decode('utf8', 'replace')); q += ln
                q = stop
    p = end
```

Then copy the matching name verbatim and replace only the ABI tag with `*`.

## What is on the list today

Roughly half the entries match; the rest name functions that `-O3` inlined away. The two that
carry their weight and are easy to get wrong:

| entry | why |
|---|---|
| `__func<…>::operator()()` of the glfw/touch lambdas | the event queue calls them through `std::function` — exactly the edge `IGNORE_INDIRECT` hides |
| `__thread_proxy*<… ProgressBar::orderWith… …>(void*)` | `ProgressBar` runs the task on a `std::thread`, and pthread enters the body through a function pointer |

The thread bodies exist only in a pthreads build: `MRProgressBar.cpp` guards them with
`#if !defined( __EMSCRIPTEN__ ) || defined( __EMSCRIPTEN_PTHREADS__ )` and falls back to
`emscripten_async_call` otherwise. That is why upstream's own list has no such entry — and why
ours needs one.

`MR::protectedLaunchPhase` and the two `<int ()>` entries under it stand between `main` and
`MR::Viewer::launch`: MeshLib runs the launch through a `std::function<int ()>`. At `-O3` they are
inlined into `main` and match nothing; a build that keeps them apart, Debug first of all, needs them.

## The single threaded build

It links with asyncify and the same list since SI-4446; before that it was switched off there (SI-3108),
and the viewer ran on `emscripten_set_main_loop`, redrawing every frame of the browser. The entries of the
thread bodies match nothing in it, which costs a warning and nothing else.

What differs is who starts the work. Without threads `ProgressBar` runs a task from
`emscripten_async_call`, a fresh entry from JS and not a frame of the main loop: nothing called there may
reach `emscripten_sleep`, since there is no instrumented stack under it to unwind. `-sASYNCIFY_ADVISE` on
the single threaded link shows whether anything does.
