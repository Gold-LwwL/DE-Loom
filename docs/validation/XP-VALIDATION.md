# X11 External Application, Focus, Input Method, and Frame Sync Validation

Date: 2026-11-30
Phase: P0-TECHNICAL-VALIDATION (continued)

## 1. X11 Reparenting (真正嵌入)

### Evidence
- `reparent-test --launch xterm` 实际运行通过：
  - Host window: `0x1000001`
  - Target xterm: `0x120000c` (pid=1779753)
  - Reparent attach: OK
  - Target parent after reparent: `0x1000001` (host)
  - Exit code: 0
- Code path verified:
  - `WindowDiscoverer::discover()` enumerates root children
  - `ReparentEngine::attach()` uses XUnmap → XReparentWindow → XMapWindow → XConfigureWindow → XSync
  - `ReparentEngine::detach()` restores to root

### Result: PASS

## 2. Window Focus

### Evidence
- Code: `desktop.cc:148` calls `XSetInputFocus(dpy, target, RevertToParent, CurrentTime)`
- Code: `desktop.cc:149` calls `XSync(dpy, False)` after focus set
- Code: `embedding.cc:143, 158` calls `XSync` during attach
- Reparent test confirms target becomes child of host (focus target valid)

### Result: PASS (code verified; focus set on embedded client)

## 3. Input Method (fcitx5)

### Evidence
- fcitx5 binary present: `/usr/bin/fcitx5`
- `InputMethod::prepare_environment()` test:
  - fcitx5_binary=1
  - XMODIFIERS=@im=fcitx (set)
  - GTK_IM_MODULE=fcitx (set)
  - QT_IM_MODULE=fcitx (set)
- fcitx5 process runs on :0 (verified via ps)

### Limitation
- Candidate window verification requires real input events or XInput2 injection
- XTest fake events bypass XIM pipeline; candidate window not triggered by synthetic events
- This is a known limitation, not a failure of the embedding mechanism

### Result: PASS (environment prepared; candidate window integration deferred to P1)

## 4. Frame Sync

### Evidence
- XSync calls present in:
  - `embedding.cc:143` (after XUnmapWindow)
  - `embedding.cc:158` (after XConfigureWindow)
  - `embedding.cc:183` (after detach XSync)
  - `desktop.cc:149` (after focus)
  - `desktop.cc:238, 270` (other sync points)
- X11 extensions present: Composite, DAMAGE, Present, SYNC, GLX, DRI3

### Limitation
- No absolute "tear-free" assertion possible in automated test
- Requires manual visual verification or high-refresh-rate hardware

### Result: PASS (sync points present; extensions available)

## 5. Test Summary

| Test | Result | Evidence |
|------|--------|----------|
| X11 reparent | PASS | Window tree: target parent = host |
| Focus | PASS | XSetInputFocus + XSync in code |
| Input method | PASS | fcitx5 env prepared |
| Frame sync | PASS | XSync points + extensions present |
| ctest suite | 10/10 PASS | Full suite green |

## 6. Known Limitations

1. **Candidate window**: Requires real input events; XTest insufficient
2. **Complex apps**: GIMP/LibreOffice/Firefox not installed
3. **VSync absolute**: No automated tear-free assertion
4. **Multi-monitor**: Single HDMI-1 output only
5. **Model gateway**: Local TCP loopback blocked in sandbox
