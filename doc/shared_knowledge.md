## Debugging crashes and memory errors

### A. When your program crashes or behaves incorrectly, you can use several tools to diagnose the issue. Here are the main options:

- gdb: interactively debug crashes and get native backtraces quickly — use first when program crashes.
- valgrind: find memory errors (use-after-free, invalid reads/writes, leaks) over a run — use after gdb if you suspect memory bugs.
- ulimit (core dumps): produce a core file on crash so you can post‑mortem with gdb (non‑interactive); useful when crash is hard to reproduce under gdb.

### B. Which to run now
1. If it crashes reproducibly: run gdb to get a full backtrace (fast).
2. If crash is intermittent or you want offline analysis: enable core dumps with ulimit, run normally, then inspect core with gdb.
3. If gdb shows memory corruption or valgrind previously reported invalid reads: run valgrind to pinpoint memory misuse (but expect much slower execution and different timing).

### C. Commands (copy/paste)

1) Rebuild with debug symbols
```bash
make clean && make
```

2) Interactive gdb (recommended first)
```bash
gdb --args ./ssl_ffplayer 171.244.39.85 8080 ./cert/client_signed.crt ./cert/client.key none ./sdp/relay.sdp
# at (gdb) prompt:
run
# after crash:
thread apply all bt full
```

3) Non-interactive gdb (capture to file)
```bash
gdb --batch --quiet --args ./ssl_ffplayer 171.244.39.85 8080 ./cert/client_signed.crt ./cert/client.key none ./sdp/relay.sdp \
  -ex "run" -ex "thread apply all bt full" > gdb_bt.log 2>&1
```

4) Enable core dumps (ulimit) and run normally
```bash
ulimit -c unlimited
# (optional) make sure core files go to working dir
sudo sysctl -w kernel.core_pattern=core
./ssl_ffplayer 171.244.39.85 8080 ./cert/client_signed.crt ./cert/client.key none ./sdp/relay.sdp
# after crash, examine:
gdb ./ssl_ffplayer core -ex "thread apply all bt full" -ex "quit" > core_bt.log 2>&1
```

5) Valgrind (heavy, use to find membugs)
```bash
valgrind --tool=memcheck --leak-check=full --show-leak-kinds=all --track-origins=yes \
  ./ssl_ffplayer 171.244.39.85 8080 ./cert/client_signed.crt ./cert/client.key none ./sdp/relay.sdp \
  > valgrind.log 2>&1
# Inspect valgrind.log for invalid-read/invalid-write traces.
```

Optional: AddressSanitizer (fast, but requires rebuild)
```bash
# edit Makefile CFLAGS: add -fsanitize=address -fno-omit-frame-pointer -g
make clean && make
./ssl_ffplayer ...    # runs faster than valgrind and catches many memory errors
```

#### Notes / tips
- gdb gives the exact crashing function/line quickly — paste the "thread apply all bt full" output here and I’ll point to the fix.
- Valgrind is slow and can change network timing (it often masks race/timing bugs). Use it when gdb/backtrace implicates memory corruption.
- Use ulimit/core if crash happens only when not under gdb (or to preserve system timing).
- If you see valgrind reports inside dynamic loader (rtld), those can be benign; focus on traces that include your code (player.c, net.c, etc.).

## Which mode do you prefer (interactive gdb, batch gdb log, or run+core)?

Short answers first, then practical troubleshooting and commands.

### 1. If 'thread apply all bt full' prints nothing, that does NOT prove there is no bug.
- That command prints a backtrace for every thread at the point where gdb is stopped. If gdb never stopped the program at a crash or breakpoint, there will be nothing useful to print.
- Many bugs do not cause an immediate crash (logic errors, deadlocks, data corruption, memory leaks, use-after-free that only manifests later, races, etc.). So a blank backtrace ≠ “no bug”.
- Even for crashes you can get limited information if the binary is stripped or built without debug info (-g), or if frames are optimized away (-O2), or if gdb wasn’t actually attached to the crashing process.

### 2. Why your non-interactive gdb log is empty
#### Possible causes and fixes:
- Your program did not crash or stop: If the program runs and exits normally, running gdb --batch -ex "run" -ex "thread apply all bt full" will not show a meaningful backtrace. gdb only prints backtraces when it is stopped on a signal/exception or you provide a core file.
- --quiet suppresses gdb headers/messages. That can make the output look empty. Try removing --quiet to see messages.
- Commands not executed because gdb didn’t start or got different arguments: verify the command line is correct (no misplaced backslashes or quoting issues).
- The program crashed before gdb could run the -ex commands, or gdb never hit a stop (e.g., you used --batch without --args correctly). Try running interactively to observe what happens.
- Output redirection: your shell redirection > gdb_bt.log 2>&1 should capture stdout+stderr, but confirm the command actually executed (check exit code).
- Program needs input or blocks on network I/O: the program may hang and produce no output; gdb will wait.
- Stripped/optimized binary: gdb will still print at least thread headers/addresses usually, but source lines and local vars may be missing.

#### Practical suggestions:
- Add explicit logging inside gdb:
  - Use gdb's logging: -ex 'set logging file gdb_bt.log' -ex 'set logging overwrite on' -ex 'set logging on' -ex 'run' -ex 'thread apply all bt full' -ex 'quit'
- Use --batch (non-interactive) but remove --quiet for diagnosis:
  gdb --batch --args ./ssl_ffplayer <args> -ex "set pagination off" -ex "run" -ex "thread apply all bt full" -ex "quit" > gdb_bt.log 2>&1
- If you want post-mortem on a crash, enable core dumps and examine the core:
  ulimit -c unlimited
  run your program (let it crash)
  gdb ./ssl_ffplayer core -ex "thread apply all bt full"
- Build with debug symbols: compile with -g and without stripping; compile with -O0 when investigating.
- If your program crashes immediately or spawns children, consider attaching to the PID with gdb -p <pid> or use --args correctly.
- To capture a crash right when it happens, you can use: gdb --quiet --eval-command="set pagination off" --eval-command="run" --eval-command="thread apply all bt full" --batch --args ./yourprog args...

### 3. How to inspect valgrind.log and find bugs
Valgrind is excellent at detecting memory errors; here is how to use and interpret it.

#### Run valgrind with useful options:
- valgrind --leak-check=full --show-leak-kinds=all --track-origins=yes --errors-for-leak-kinds=definite,possible --log-file=valgrind.log ./ssl_ffplayer <args>
  - --track-origins=yes helps find where uninitialized values originated (costly but useful).
  - --leak-check=full prints allocation stacks for leaks.
  - --show-leak-kinds=all shows definite/indirect/possible/still-reachable.
  - Use --tool=memcheck (default) for memory errors. Use helgrind/DRD for thread races.

#### Interpreting valgrind.log:
- Scan for “ERROR SUMMARY:”: shows number of memory errors found. If 0 errors, mem errors are not detected (but leaks can still exist).
- Look for messages like:
  - “Invalid read of size X” or “Invalid write of size X”: indicates out-of-bounds read/write (likely a bug).
  - “Use of uninitialised value”: a variable is used before being initialized.
  - “Conditional jump or move depends on uninitialised value(s)”: control flow depends on uninitialized memory — often serious.
  - “Invalid free() / Mismatched free() / double free”: freeing memory incorrectly.
  - “Address X is 0 bytes inside a block of size Y allocated at: ...” — shows allocation stack trace.
- Each error block contains a stack trace: start with the topmost frame in your code. That’s where the invalid operation was observed; follow down to the allocation site to see where the buffer/pointer came from.
- For leaks, look at the “definitely lost” counts and the allocation stacks for those allocations. “definitely lost” = almost certainly a leak. “still reachable” might be intentional (singletons, caches).
- Use the stack traces to find the source file/line if binary has debug symbols (-g). If lines are missing, rebuild with -g.

#### Practical workflow:
- Reproduce with debug build (-g) and no optimizations if needed.
- Run valgrind with --track-origins=yes for uninit value errors.
- Open valgrind.log and grep for keywords:
  - grep -n "Invalid" valgrind.log
  - grep -n "Use of uninitialised" valgrind.log
  - tail -n 200 valgrind.log | less
- For each error, inspect the stack trace and fix the code at the topmost user frame.
- After fixing, re-run valgrind until errors are gone.
- Use suppression files for known false positives (third-party libs).

#### Extra tips:
- For intermittent crashes caused by memory corruption, valgrind can catch the corruption location (it often reports the invalid write that later causes a crash).
- For threaded programs use helgrind or drd to detect races:
  valgrind --tool=helgrind --log-file=hg.log ./yourprog
- If valgrind is too slow or produces no errors but you still crash, use core + gdb to get the backtrace, or use ASAN (AddressSanitizer) for faster runtime checks:
  - Compile with -fsanitize=address -g -O1 and run; ASAN gives readable diagnostics.

#### Short checklist to gather useful diagnostics:
- Rebuild with -g and no strip.
- Ensure ulimit -c unlimited if you want core dumps.
- Try interactive gdb first to see what happens.
- Use gdb logging: set logging on and run.
- Use valgrind with --track-origins=yes and examine valgrind.log for “Invalid” / “Use of uninitialised” / leak summaries.
- For threading bugs, use helgrind.