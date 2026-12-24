# Installing and starting apps from sqterm (draft)

> sqIDE has sqterm's shell, and serves the same API with the same code:
> squared's `sq.android` (since 2026-12-24). This page is sqterm's; where it
> says sqterm, sqIDE does the same (its provider's authority is
> `dev.squared.sqide.files`).

Status: agreed (2026-11-22). Built: `status`, `launch`, `install`,
`uninstall` and `open` (2026-12-24) in the app, and `sqterm-api`,
`sqterm-launch`, `sqterm-install`, `sqterm-uninstall` and `sqterm-open`
(the sqterm-tools sqterm package, version 4); squared's `build/android.lua`
uses them inside sqterm. Still to do: `usb` and `sqterm-adb`. The install
hang of 2026-12-23/24 and its fix: "Waiting on the person", below. Since
2026-12-24 the app's side is squared's `sq.android`, shared with sqIDE.

## What it is for

`sqmake install` and `sqmake run` on the phone go through `tools/device.sh`,
which needs adb: Wireless debugging on, paired, connected, and connected
again each time Wi-Fi drops. Without adb, `install` hands the APK to
`termux-open`, which sqterm does not have, and `run` cannot work at all.

sqterm is itself an Android app, and every command typed in it runs as that
app's own Linux user. So sqterm can do what adb is used for here, through
Android's own APIs, with nothing to pair:

- install an APK (Android asks the person to confirm, as for any installer)
- start an installed app
- uninstall one (Android asks)

Out of scope: reading another app's log. Android gives that only to adb (or
to the system); a debug build's own log already reaches sqterm through
DEV_LOG and the Console, without logcat.

## The parts

```
sqmake run ─► squared/build/android.lua ─► sqterm-install ─► sqterm (the app)
                (verbs: what run means)     sqterm-launch     PackageInstaller,
                                            (commands)        startActivity
```

1. **The app's side**, squared's `sq.android` (its `docs/developer/android.md`;
   sqterm's own `sq_android/api.cpp` until 2026-12-24, moved so sqIDE, which
   has sqterm's shell, serves the same code): a small service on a Unix
   socket, `$PREFIX/var/run/sqterm.sock`. Only sqterm's own user can open it
   (it sits in the app's private files), which is exactly the user every
   shell and tool in sqterm runs as; nothing else on the phone can reach it.
   It answers one JSON request with one JSON response, as the SDK's tools do
   (squared's `docs/developer/sdk-tools.md`), through sq.data.
2. **The commands**, one job each, named as Termux names its own
   (`termux-open`, `termux-usb`): each sends one request to the socket and
   prints what comes back, and each is useful without sqmake.

   | command | does |
   |---|---|
   | `sqterm-open [--send] [--chooser] [--content-type TYPE] PATH\|URL` | hands a file or link to Android (an APK: Android's own installer, as `termux-open`); `--send` shares it instead |
   | `sqterm-install APK` | installs, and waits for Android's answer |
   | `sqterm-uninstall PACKAGE` | Android asks, then it is gone |
   | `sqterm-launch PACKAGE` | starts an installed app (its launcher activity) |
   | `sqterm-usb` | a USB device, by Android's permission prompt (as `termux-usb`) |
   | `sqterm-adb` | adb to a USB device through `sqterm-usb` (as `termux-adb`): logcat with no Wi-Fi |

   One static C++23 program, packaged like sqedit, installed under each
   name (it reads `argv[0]`), so the family stays one package.
3. **The platform file** (`squared/build/android.lua`): inside sqterm
   (`SQTERM=1`, the commands installed) `install` is `sqterm-install`,
   `run` is `sqterm-install` then `sqterm-launch`, `uninstall` is
   `sqterm-uninstall`; `logcat` and `devices` stay adb's (`tools/device.sh`,
   which can reach adb through `sqterm-adb`). Elsewhere, `tools/device.sh`
   as now. A project's `app.device` still wins. Nothing else changes: not
   sqmake, not the template.

## The requests

```json
{"sq": 1, "command": "open", "args": {"target": "/abs/path/file.pdf", "type": "application/pdf", "send": false, "chooser": false}}
{"sq": 1, "command": "install", "args": {"apk": "/abs/path/build/game.apk"}, "progress": true}
{"sq": 1, "command": "launch", "args": {"package": "dev.me.game"}}
{"sq": 1, "command": "uninstall", "args": {"package": "dev.me.game"}}
{"sq": 1, "command": "usb", "args": {"device": "/dev/bus/usb/001/002"}}
{"sq": 1, "command": "status", "args": {}}
```

A request with `"progress": true` gets, before its response, one line for
each step a person would want to see, `{"sq": 1, "progress": "..."}`:
handed to Android, waiting for sqterm to be on screen, the prompt showing,
Android slow to ask (Play Protect). `sqterm-install` and `sqterm-uninstall`
ask for them and print each as it comes.

`install` takes the APK's absolute path (`sqterm-install` makes it so) and
answers when Android has finished: `{"ok": true, "result":
{"package": ..., "version_code": ...}}`, or an error with Android's own
status and message (`STATUS_FAILURE_CONFLICT`: signed with another key;
`STATUS_FAILURE_ABORTED`: the person said no). `status` says, as `can_install`, whether
sqterm may install at all (below), so `sqmake devices` can say what to do.
`usb` answers with a file descriptor for the device, passed over the socket
(SCM_RIGHTS), after Android's permission prompt: what `sqterm-adb` and
libusb need.

## How the app does each, with no Java

squared's apps have no Java: the activity is a NativeActivity from the shim
dex (`squared/tools/dexgen`). Native code reaches Android through JNI, on
the activity's VM.

- **Install**: `PackageInstaller` sessions. Create a session, write the
  APK's bytes into it (`openWrite`, from native code: no file has to be
  shared, so no FileProvider and no content:// URI), then commit with an
  IntentSender. The IntentSender is a PendingIntent to squared's shim
  receiver, `dev.squared.ResultReceiver`, whose `onReceive` is native: the
  result arrives whether or not sqterm is in front, and brings nothing to
  the front (the activity's `onNewIntent` would, `singleTask` as it is).
  `STATUS_PENDING_USER_ACTION` carries Android's confirmation screen, which
  sqterm starts; the final status arrives the same way, and the request is
  answered then.
- **Open**: an ACTION_VIEW intent (ACTION_SEND with `--send`). A file is
  offered through squared's shim provider, `dev.squared.FileProvider`, as
  `content://dev.squared.sqterm.files/TOKEN/NAME`, read only, with
  FLAG_GRANT_READ_URI_PERMISSION, since Android gives other apps no file://
  paths. TOKEN is random and known only to that open (the newest 64 are
  kept), so a granted app reads the one file it was given. The provider's
  `onCreate` answers true from the dex (it runs as the process starts,
  before any native is registered); its other methods are native
  (`getType`, `openFile`, `query` for the name and size). The type comes
  from the extension (MimeTypeMap; `.apk` is
  `application/vnd.android.package-archive`) unless `--content-type` says.
  Like `launch`, it works only while sqterm is on screen.
- **USB**: `UsbManager.requestPermission`, then `openDevice`; its file
  descriptor goes back over the socket.
- **Start**: `PackageManager.getLaunchIntentForPackage`, then
  `startActivity`. sqterm is in front when the person types, so Android
  lets it start another app.
- **Uninstall**: `PackageInstaller.uninstall` with the same IntentSender;
  Android asks.

What the shim dex needs: `dev.squared.ResultReceiver`, a BroadcastReceiver
whose `onReceive(Context, Intent)` is native (dexgen writes it; 256 bytes
more in the dex).
What the manifest needs: `REQUEST_INSTALL_PACKAGES` (and
`REQUEST_DELETE_PACKAGES`). The first time, Android sends the person to
Settings, "Install unknown apps", to allow sqterm; `status` reports
whether that has been done.

## Waiting on the person (the hang of 2026-12-23/24)

`sqmake --debug install` stopped at "asking Android to install ... (confirm
on the screen)" and never went on; sometimes a prompt turned up much later.
sqmake was not the cause: it runs the `install` action attached and waits
for `sqterm-install`. Two things in the app were:

1. **Android blocked the prompt.** Since Android 10, an app may start an
   activity only while it has a window on screen (developer.android.com,
   "Restrictions on starting activities from the background"); a blocked
   start fails in silence, with only a line in the system log. sqterm
   started the confirmation from its receiver whenever
   STATUS_PENDING_USER_ACTION came, so after a long build, with sqterm out
   of sight, it was dropped.
2. **One stuck request held up every other.** The API served one
   connection at a time and an install waited up to 10 minutes, even after
   its command had gone (Ctrl+C, Ctrl+Z, a closed shell). Every retry, and
   every `status`, queued behind it; when the old prompt did show, a
   retry's came after it.

Since 2026-12-24:

- The API follows the activity's onResume and onPause. The confirmation is
  started at once when sqterm is on screen, and otherwise kept and started
  the moment sqterm comes back; the command says which.
- Each connection has its own thread (8 at once), so `status`, `launch` and
  `open` never wait behind an install.
- A waiting install whose command has gone (a hang-up on the socket) is
  abandoned (`PackageInstaller.abandonSession`), and a new install replaces
  one still waiting, so a prompt never turns up with nobody waiting for it.
  A result for a request nobody waits for is dropped, prompt and all.
- At start the app abandons sessions an earlier process left, and request
  ids come from the clock, so an old PendingIntent never answers a new
  request.
- With no prompt after 20 seconds, the command says Android may still be
  checking the APK: Play Protect's scan of a sideloaded app is Android's
  own, and can take a while; sqterm can only say so.

## The one real limit: a prompt on every install

Android 12 lets an installer update an app it installed itself without
asking again (`setRequireUserAction(USER_ACTION_NOT_REQUIRED)`), but only
for an installer that targets a recent SDK (30 or later; 33 and 34 tighten
it). sqterm targets 28, so every `sqmake install` shows Android's "Update
this app?" once, one tap. That is still no adb, nothing to pair, and works
offline; moving sqterm's target SDK up removes the tap, and is its own
decision (the foreground service rules, storage access).

## Order of work

1. The shim's `ResultReceiver` (squared, dexgen), and the manifest
   permissions and receiver.
2. The socket service in `sq_android/`, with `status` and `launch` first
   (no confirmation flow), then `install` and `uninstall`.
3. The commands (one package), `sqterm-launch` and `sqterm-install` first,
   and `squared/build/android.lua` using them inside sqterm.
4. On the phone: `sqmake run` with Wireless debugging off.
5. `sqterm-open` (the ContentProvider; done 2026-12-24). Later: `sqterm-usb` and
   `sqterm-adb`.

## Decisions

- Decided: the commands are named as Termux's are, `sqterm-*`, one job each.
- Decided: one tap per install is fine for now; raising sqterm's target
  SDK is its own decision, later.
