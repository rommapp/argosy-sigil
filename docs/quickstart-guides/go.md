# Go

`import sigil "github.com/rommapp/argosy-sigil/bindings/go/v2"` (cgo).
On Windows cgo links with MinGW gcc, so build sigil with MinGW too; it
can't link the `.lib` archives MSVC makes
([building.md](../building.md#windows)). Failures return a sentinel per C code
(`sigil.ErrNotFound`, `sigil.ErrNeedsKey`, `sigil.ErrIO`, ...) for
`errors.Is`.

## 0. Add the module

No prebuilt package exists for Go. The binding links sigil's static
libraries from the checkout it sits in, so `go get` alone can't build it. Check out a release tag beside your
module and build the libraries there:

```sh
git clone --branch v2.0.0 --recurse-submodules https://github.com/rommapp/argosy-sigil.git
cmake -B argosy-sigil/build -S argosy-sigil -DSIGIL_BUILD_CLI=OFF -DSIGIL_BUILD_TESTS=OFF
cmake --build argosy-sigil/build --target sigil
```

The "Source code" zip and tarball GitHub generates for a release lack the
submodules sigil builds from (libchdr and tiny-AES-c). Use a recursive
clone, or the release's `sigil-<tag>-source.tar.gz`, which holds them;
unpacked, it stands in for the `argosy-sigil` folder above.

`sigil.go` looks for the libraries in `build/` at the checkout's root
(`make build` in `bindings/go` runs the same two cmake commands). Then
point your `go.mod` at the checkout:

```
require github.com/rommapp/argosy-sigil/bindings/go/v2 v2.0.0

replace github.com/rommapp/argosy-sigil/bindings/go/v2 => ../argosy-sigil/bindings/go
```

The `replace` path is relative to your `go.mod`. To move to a new
release, check out its tag, rebuild the libraries and update the
`require` line.

## 1. Identify the game

Once, at import. Skip when the result is already stored.

```go
sigil.Extract(
    path string,          // required. Rom file.
    platform Platform,    // required. sigil.PlatformPSP etc., or sigil.PlatformFromSlug(slug).
                          //   sigil.PlatformAuto sniffs the extension; a bare .iso or .zip needs one.
    opts *Options,        // optional, nil for defaults.
) (*Result, error)        // Error when nothing identified the file.

type Options struct {
    SwitchProdKeysPath      string   // optional. Switch prod.keys file.
    SwitchProdKeysBlob      []byte   // optional. Switch prod.keys contents. Wins over the path.
    SwitchHeaderKey         []byte   // optional. Switch header key, 32 bytes. Wins over both.
    DisableFilenameFallback bool     // optional. Fallback is on unless set: the file name is scanned
                                     //   when the binary gives nothing; Source reports which happened.
    Allow3DSHomebrew        bool     // optional.
}
```

```go
type Result struct {
    TitleID           string             // "" on gb, gbc, gba, snes. A Switch update or DLC gives its game's id.
    RawSerial         string             // As found in the binary; a Switch update's or DLC's own id.
    SaveID            string             // On-disk name the emulator keys the save by. "" on gb, gbc, gba, snes.
    Platform          Platform
    PlatformSlug      string
    Source            Source             // SourceBinary, SourceFilename.
    Usage             Usage              // UsageFolderExact, UsageFolderPrefix, UsageFileExact,
                                         //   UsageFilePrefix, UsageFolderSplit. identification.md, "usage", says how
                                         //   to apply SaveID for each.
    Experimental      bool
    SwitchContentType SwitchContentType  // SwitchContentUnknown, Application, Patch, Addon.
    TitleVersion      uint32             // Switch only.
    Features          uint32             // Bit set. FeatureRTC: cart has a clock. HasRTC() reads it. FeatureGBA*: a GBA cart's save chip.
    N64Header         string             // N64 only. The cart's name; "" when not plain ASCII.
    N64MD5            string             // N64 only. The ROM's MD5 in .z64 byte order, uppercase.
    N64MD5N64         string             // N64 only. The same in .n64 byte order, as Project64 hashes it.
    N64SHA256         string             // N64 only. The ROM's SHA-256 in .z64 byte order, uppercase.
    N64Gopher64Name   string             // N64 only. The name Gopher64 puts before that hash.
    XboxSignatureKey  string             // Xbox only. The disc's key for the game's saves, in hex.
    HeaderTitle       string             // Dreamcast, Saturn, Sega CD. The game's name in the disc header.
    GenesisRAMType    uint32             // Genesis. The header's backup RAM type, bytes 0x1B2-0x1B3.
    GenesisRAMStart   uint32             // Genesis. The backup RAM's first address.
    GenesisRAMEnd     uint32             // Genesis. The backup RAM's last address.
    DiscNumber        uint32             // Which disc of its set, from 1, as the disc's header says; 0 if not.
    DiscCount         uint32             // How many discs the set has, as the header says; 0 if not.
}
```

For an N64 ROM, `Extract` reads the whole file to fill the two MD5s; the
standalone N64 emulators name saves from them.

An `.m3u` of a disc platform gives its first disc's result. Every disc's
id goes in `GameIDs` at sync time
([playlists](../identification.md#playlists)):

```go
sigil.ExtractDiscs(
    path string,          // required. An .m3u, or any rom Extract takes.
    platform Platform,    // as for Extract.
    opts *Options,        // as for Extract.
) ([]*Result, error)      // One per disc, in the playlist's order. Extract's error for the first disc;
                          //   a later disc that can't be read gives PlatformAuto and every id "".
```

A Switch XCI or NSP needs keys unless it carries a ticket: without them
`Extract` gives the game its tickets name, or `sigil.ErrNeedsKey` when they
name none, and with keys that don't open the content (a key
file older than the dump, or a wrong header key)
`sigil.ErrKeysIncompatible`.

Store `TitleID`, `SaveID`, `RawSerial`, `PlatformSlug`, `Features`,
for N64 the `N64*` fields, for Xbox `XboxSignatureKey`, and for Dreamcast, Saturn and Sega CD
`HeaderTitle` ([shared product numbers](../identification.md#shared-product-numbers)), and for Genesis the `GenesisRAM*` fields
Pizza Boy SC's saves need ([genesis](../platforms/genesis.md#pizza-boy-sc)). Rebuild the result from them later, or
build one for a platform sigil cannot extract (Nintendo DS returns an error):

```go
sigil.PersistedResult(
    platformSlug string,   // required. Slug from identification.md, or nds, fds.
    titleID string,        // required. Stored TitleID, or "" when the platform has none.
    saveID string,         // required. Stored SaveID, or "" when the platform has none.
    features uint32,       // required. Stored Features, or 0.
) *Result
```

Then set `RawSerial`, the `N64*` fields and `XboxSignatureKey` on the
returned result: pcsx_rearmed's serial cards are named from `RawSerial`,
the standalone N64 emulators' saves from the `N64*` fields, and Xbox saves
are signed again with `XboxSignatureKey`. `N64GoodName`,
mupen64plus's goodname for the ROM, lets restore name its first save
(save-units.md, `{m64p_save_name}`).

When the file can't be read but the game's serial is known (RomM's
`title_id`), build the result from the serial; `Source` is `SourceID`. See
[identification.md](../identification.md#known-ids) for the forms it reads:

```go
sigil.ResultFromID(
    platform Platform,  // required. Not PlatformAuto.
    gameID string,      // required. The whole serial: "SLUS-20152", "ULUS10064", a 16-hex title id;
                        //   for Saturn and Sega CD the stored TitleID, as written.
) (*Result, error)      // ErrNotFound when the platform's pattern doesn't read all of it
```

## 2. Locate the saves

At sync time. No save is read.

```go
sigil.LocateSaves(
    game *Result,          // required. Step 1.
    core string,           // required. Layout id of the emulator running the game; see below.
    contentPath string,    // required. The path you handed the emulator, verbatim: rom, .m3u, .cue,
                           //   .chd, or archive.zip#member.ext when a member was loaded. Only the
                           //   file name part is used.
    opts *LocateOptions,   // optional, nil for none.
) (*SaveUnit, error)       // Hashes empty, except on a layout with profiles given a SaveRoot, where
                           //   sigil reads the profile list and fills them.

type LocateOptions struct {
    SaveRoot string             // optional. Directory the emulator writes this game's save into.
                                //   RetroArch: savefile_directory, plus the core-named subfolder when
                                //   sort_savefiles_enable is on. Sigil lists it and the subfolders the
                                //   core writes into.
    Listing  []string           // optional. Instead of SaveRoot: every file directly in the root plus
                                //   every file under LayoutSubdirs(core), twelve levels deep, as
                                //   root-relative / paths. ListSaveRoot builds this.
    Options  map[string]string  // optional. Core option key to value, the strings the core defines
                                //   and RetroArch writes to <core>.opt, never display labels:
                                //   {"genesis_plus_gx_system_bram": "per game"}. Pass all of them;
                                //   only the keys the row names are read.
    Profile  string             // optional. Layouts with profiles: the profile whose saves to take,
                                //   by Profile.ID.
}
```

`core` names the emulator, because each keeps its saves differently. For
a libretro core, pass the core's name without `_libretro`
(`genesis_plus_gx`, `mednafen_psx_hw`). For a standalone emulator, pass
its layout id (`dolphin_standalone`, `pcsx2_standalone`, `eden`).
[platforms/](../platforms/README.md#layouts) lists every id with its
emulator. An id with no row gets the libretro default (`<stem>.srm`, plus
`<stem>.rtc` when the cart has a clock), which fits an unlisted libretro
core but names nothing an unlisted standalone emulator writes.

If `Alternates` is not empty, the root holds this game's saves under
other option values, such as Beetle Saturn's `.bkr` from a build older
than its save-method option. Ask the user, or call again with each
alternate's `Options`; sigil never picks one itself.

A listing you build yourself has to recurse the way `ListSaveRoot` does,
into folders as well as files. Sigil tells a PCSX2 folder card from a file
card by its contents: `memcards/Mcd001.ps2` is a folder card when the
listing holds paths below it (`memcards/Mcd001.ps2/_pcsx2_superblock`), and
a file card when it is listed alone.

On a folder layout (the Switch, Wii U, PS Vita, PS3, PSP and 3DS
emulators; [platforms/](../platforms/README.md#layouts) lists them), the
save root may be any folder around the emulator's own: its base (the
folder holding `nand/`, `bis/`, `mlc01/`, `ux0/`, `dev_hdd0/`, `PSP/` or
`sdmc/`), a folder above it, or one inside it such as a profile's save
folder. Sigil re-roots at the base and takes the profile the root lies in.
Member paths are then relative to the base, which `SaveBase` returns.
[save-units.md](../save-units.md#profiles) has the folders and the profile rules.

With two or more profiles and none picked, `Collect` and `Restore` return
`ErrAmbiguous`. If you don't know which profile the user plays as, ask
them: `ListProfiles(core, saveRoot)` lists the emulator's profiles without
a game, and the `*ProblemError`'s `Profiles` holds the same list. Pass the
answer as `Profile` and keep it per user.

```go
type SaveUnit struct {
    Key          string        // Stem, or SaveID for folder layouts.
    Shape        SaveShape     // SaveShapeSingle, SaveShapeMulti, SaveShapeFolder. SaveShapeNone
                               //   when nothing is there.
    Members      []SaveMember  // Files present.
    Expected     []SaveMember  // Files the core should have written but has not: every applicable
                               //   primary, plus the rtc file when the cart has a clock.
    Unkeyed      []string      // Root files shared by every game. Never bundle them.
    Artifact     string        // File name the upload travels under.
    ContentHash  string        // "" until step 3.
    IdentityHash string        // "" until step 3.
    Alternates   []SaveAlternate // Listed files other option values would take.
}

type SaveAlternate struct {
    Path    string            // Root-relative.
    Shared  bool              // A file every game shares.
    Options map[string]string // The values that take it; pass them as Options to read it.
}

type SaveMember struct {
    Path    string    // Root-relative.
    Entry   string    // Archive entry name.
    Role    SaveRole  // SaveRolePrimary, SaveRoleSidecar, SaveRoleRTC.
    Present bool
    Area    SaveArea  // SaveAreaAccount or SaveAreaDevice on a layout with profiles, SaveAreaNone elsewhere.
}
```

## 3. Hash the saves

When you need to compare with the server.

```go
sigil.HashSaves(
    unit *SaveUnit,     // required. Step 2. Filled in place.
    saveRoot string,    // required. Directory its paths are relative to.
) error                 // sigil.ErrIO when a member cannot be opened.
```

```go
unit.ContentHash   // What RomM stores for the artifact and compares against.
unit.IdentityHash  // The same over the saves alone, leaving out the clock file.
```

Compare `ContentHash` with RomM's. `IdentityHash` is sigil's own: RomM
never sees it, and sync's `Changed` is already built on it, so a clock
that ticked doesn't read as a new save. Most clients never read it.

## Upload and restore

`Collect` and `Restore` (see [Sync](#sync)) build and unpack the
artifact for you. One round trip, with `romm` and `store` standing for
your own server client and storage:

```go
const core, content, root = "pcsx_rearmed", "Chrono Cross (USA).cue", "/saves/psx"

// After the game closes: collect, upload what changed, then keep the state.
res, err := sigil.Collect(game, core, content, root, &sigil.SyncOptions{State: store.State(game)})
if err != nil {
    return err
}
if res.Changed && res.Data != nil {
    if err := romm.UploadSave(game, res.Artifact, res.Data, res.ContentHash); err != nil {
        return err
    }
    store.SetState(game, res.State) // only once the upload succeeded
}

// Before the next launch: put the server's save back.
unit, err := romm.DownloadSave(game)
if err != nil {
    return err
}
opts := &sigil.SyncOptions{State: store.State(game)}
res, err = sigil.Restore(unit, game, core, content, root, opts)
var pe *sigil.ProblemError
switch {
case errors.Is(err, sigil.ErrConflict):
    // The saves on disk changed since the last sync. Ask the user, then:
    opts.OverwriteLocal = true
    res, err = sigil.Restore(unit, game, core, content, root, opts)
case errors.As(err, &pe) && errors.Is(pe, sigil.ErrAmbiguous):
    // More than one profile could take the saves. Ask which is theirs:
    opts.Profile = askUser(pe.Profiles).ID
    res, err = sigil.Restore(unit, game, core, content, root, opts)
}
if err != nil {
    return err
}
store.SetState(game, res.State)
```

Upload `Data` under the name `Artifact`; RomM computes the same
`ContentHash`. Pass back the `State` the last call returned every time,
so sigil can tell a local change from its own last restore.

Pass the save folder's path as `saveRoot`; that is the way to sync a
folder. The C library opens it as a save folder: it lists the root,
writes each file through a temporary file renamed over it, and refuses a
path or link that leads outside the root
([sync.md, Save folders](../sync.md#save-folders)). `ListSaveRoot`
returns the same listing.

### Without collect and restore

`LocateSaves` doesn't build an upload. It gives you `Members`, the files
that make up the game's save, and you package them yourself:

1. Upload by `Shape`. `SaveShapeSingle`: send the one member's file as
   it is. `SaveShapeMulti`: zip the members yourself, each stored at the
   zip's root under its `Entry`. `SaveShapeFolder`: zip the `Key` folder
   so entries read `<key>/<file>`. Name the upload `Artifact`.
2. Compare with RomM by the `ContentHash` from step 3; it matches what
   RomM computes for that upload.
3. To restore, unpack the artifact yourself. Single: write it to the
   member's `Path`. Multi: write each zip entry to the `Path` of the
   member with that `Entry`. Folder: unzip into the key folder's parent.
   When the emulator hasn't created a primary yet, `Expected` gives its
   `Path`.

This path writes whole files, so it can't merge a game's saves into a
shared memory card or a profile folder the way `Restore` does. Use
`Collect` and `Restore` wherever they cover the system. Hash rules:
[save-units.md](../save-units.md#hash).

## Sync

`Collect` gathers one game's saves into the unit that travels to RomM;
`Restore` puts a unit back and reads it back, removing files where a save
folder holds a save the unit lacks. PS1 and PS2 memory cards, PCSX2 folder
cards, GameCube cards and Dolphin's GCI folder, Saturn and Sega CD backup RAM,
Dreamcast VMUs, the save folders the yuzu forks, Cemu, Vita3K and RPCS3
keep per user profile, and PSP save folders work today. `Restore` returns
`sigil.ErrNotFound` for a unit holding none of the game's saves, and
carries other games' saves inside a card unit onto a card holding none of
their id. The rules every system shares are
in [sync.md](../sync.md); what a unit holds, how Saturn and Sega CD saves find
their owner, and how genesis_plus_gx's region file is picked are on each
system's page under [platforms/](../platforms/README.md). For Saturn and Sega CD, build the game with
`PersistedResult("saturn", "", "", 0)` or `("segacd", ...)`.

```go
sigil.Collect(game *Result, core, contentPath, saveRoot string, opts *SyncOptions) (*SyncResult, error)
sigil.Restore(unit []byte, game *Result, core, contentPath, saveRoot string, opts *SyncOptions) (*SyncResult, error)

// The unit goes to into, created or emptied, and is synced to storage before CollectTo returns;
// into is removed on an error. "": hash alone, writing nothing. Data is nil either way; UnitSize
// is the unit's length, or hash-only its length with every file stored. ErrIO when into won't
// open; ErrUnsupportedFormat for a unit that would reach 4 GiB.
sigil.CollectTo(into string, game *Result, core, contentPath, saveRoot string, opts *SyncOptions) (*SyncResult, error)
// Restore, reading the unit from a file. ErrIO when it won't open.
sigil.RestoreFrom(unitFile string, game *Result, core, contentPath, saveRoot string, opts *SyncOptions) (*SyncResult, error)

type ProblemError struct {
    Err         error   // sigil.ErrUncollected, ErrNoSpace, ErrRegion, ErrNoTarget, ErrAmbiguous, ErrDamaged,
                        // ErrExists, ErrCrypto, ErrNeedsKey or ErrInvalidArg.
    Problem     string  // The volume, save, unit member or file at fault; for ErrAmbiguous the files, or the
                        // profiles as "id name", one per line; for ErrInvalidArg the option's key.
    BlocksShort uint32  // ErrNoSpace: blocks the save lacked; 0 when the free blocks were there but a
                        // directory slot or a Dreamcast game file's starting blocks weren't.
    Profiles    []Profile // Layouts with profiles: every profile the emulator lists.
}

type Profile struct {
    ID   string // As its save folder is named.
    Name string // The nickname; "" when the emulator keeps none.
}

type Companion struct {
    GameIDs []string // The companion's ids, as for GameIDs.
}

type OtherID struct {
    ID    string // An id on the game's own card, neither the game's nor a companion's.
    Saves int    // The saves on the card that carry it.
}

type SyncOptions struct {
    Listing        []string          // Root-relative paths; nil lists saveRoot.
    Options        map[string]string // The core's current option values.
    GameIDs        []string          // Every id the game's saves may carry: all discs of a set,
                                     //   which sigil.ExtractDiscs reads from the playlist.
    State          []byte            // What the last call returned for this platform and emulator.
    OverwriteLocal bool              // Restore: the user chose to replace saves that changed locally.
    Repair         bool              // Rebuild what ErrDamaged named, where sigil can.
    Claimed        []string          // Saturn, Sega CD, Dreamcast: names from Unowned the user gave this game.
                                     // Xbox: files ErrCrypto named, to copy as they are.
    Companions     []Companion       // Collect: games whose saves this game reads, carried in its unit on a card.
    Profile        string            // Layouts with profiles: the profile whose saves to take.
    WritesParts    bool              // Restore: an Xbox drive image's changed parts alone, in place (sync.md).
    UnitName       string            // Restore: the file name RomM stored the unit under (sync.md).
}

type SyncResult struct {
    Artifact     string    // Collect: file name the unit travels under; "" from Restore.
    Shape        SaveShape // Of the unit Collect built, or Restore received.
    Data         []byte    // Collect: the unit. nil when the game has no saves.
    ContentHash  string    // RomM content_hash of the unit Collect built, or Restore received.
    IdentityHash string    // Over the game's saves themselves; placement, timestamps and carried saves
                           //   don't move it.
    Changed      bool      // IdentityHash differs from the last sync.
    State        []byte    // Store it once the upload succeeded; pass it back next time.
    Unowned      []string  // Saturn, Sega CD, Dreamcast: the saves on a shared volume no owner rule gives
                           //   a game, for the user to claim. They stay on the volume.
    UnownedChanged int     // How many names at the front of Unowned are new or rewritten since the last collect.
    RestoreAgain bool      // The saves the last Restore wrote were overwritten, or it
                           //   stopped with some files written. Restore again instead of
                           //   uploading.
    OtherIDs     []OtherID         // Collect, card platforms: other ids on the game's own card.
    Profiles     []Profile         // Layouts with profiles: every profile the emulator lists.
    Profile      string            // The profile whose saves were taken or written; "" for none.
    MakerProfile string            // The profile the account saves' own records name as their maker
                                   //   (a Xenia Canary save's header); "" when they name none or differ.
    Alternates   []SaveAlternate   // Listed files other option values would take, as on SaveUnit.
    HardcoreMarker bool            // Restore: the unit ended in Argosy's legacy hardcore marker.
    UnitSize     uint64            // Collect: the unit's length, written or not; 0 when the game has no saves.
}
```

A companion's saves on a card travel in the game's unit beside the game's
own, outside its identity, and go back only where no save of their id is
there; [sync.md](../sync.md#companions) has the rules.

A save too large to hold in memory (a folder of a gigabyte) syncs through
files: `CollectTo("", ...)` to compare hashes, `CollectTo(path, ...)` to
write the unit for upload, and `RestoreFrom(path, ...)` for a unit
downloaded to a file. On a layout with profiles sigil then reads and
writes each save file in pieces and never holds a file or the unit whole.
[sync.md](../sync.md#large-saves) has the rules.

### Refusals

`Restore` writes nothing when it returns one of these. `Collect` returns
`ErrDamaged`, `ErrAmbiguous`, `ErrCrypto`, `ErrNeedsKey`, `ErrIO` and
`ErrInvalidArg` naming an option the same way. The errors marked "ProblemError" come as a
`*sigil.ProblemError`, which matches its error with `errors.Is` and names
what is at fault in `Problem`.
[sync.md](../sync.md#refusals) has when each one happens.

| Error | Meaning | ProblemError |
|---|---|---|
| `ErrConflict` | the saves under `saveRoot` changed since the last sync; pass `OverwriteLocal` once the user agrees | |
| `ErrUncollected` | the shared volume `Problem` names changed since the last collect or restore; collect for the game that ran last first. A volume with no record in `State` never refuses this way | yes |
| `ErrNoSpace` | the saves don't fit; `BlocksShort` says by how much | yes |
| `ErrRegion` | a carried save is from another region | yes |
| `ErrNoTarget` | the unit holds a volume or member with no file to go in | yes |
| `ErrAmbiguous` | more than one card file or profile could take the saves; ask the user, then pass the choice | yes |
| `ErrDamaged` | a file the saves are in is damaged; pass `Repair` once the user agrees | yes |
| `ErrExists` | Dolphin's GCI folder has no free name for a new save, or saves on a shared volume that aren't the game's have a unit save's name; `Problem` lists them, one per line. Ask the user and pass the game's in `Claimed` | yes |
| `ErrCrypto` | an Xbox save has to be signed again for the emulator and sigil can't find every signature in the files `Problem` lists, one per line; the game may refuse them. Pass them in `Claimed` once the user says to copy them as they are | yes |
| `ErrNeedsKey` | on Xbox, a key to sign the saves again is missing: `Problem` names the result's `xbox_signature_key` or the option `eeprom_path` | yes |
| `ErrIO` | a file the listing holds won't open, or a member's path would leave the root | |
| `ErrInvalidArg` | as a ProblemError, the emulator needs a setting `opts` didn't pass and has no default for (`xemu`'s `hdd_path`); ask the user and pass it in `Options` | when it names one |

## Memory cards

List the saves on a memory card or backup RAM volume: PS1 cards (the raw
card as `.mcr`, `.mcd` or `.srm`, DexDrive `.gme`, PSP or Vita `.vmp`),
PS2 `.ps2` file cards, GameCube raw cards, Dreamcast VMUs, and Saturn and
Sega CD backup RAM. Sync doesn't need it; it's for showing the user
what a card holds.

```go
sigil.ListCard(
    path string,        // required. The card file. Its format is detected from the content.
) (*CardListing, error) // sigil.ErrUnsupportedFormat when the file is not a card sigil reads.

type CardListing struct {
    Format         CardFormat  // CardFormatPS1Raw, CardFormatPS1GME, CardFormatPS1VMP, CardFormatPS2,
                               //   CardFormatGameCubeRaw, CardFormatDreamcastVMU,
                               //   CardFormatSaturnBackup, CardFormatSegaCDBRAM.
    TotalBlocks    uint32
    FreeBlocks     uint32      // Blocks a new save can use.
    FreeSlots      uint32      // Directory slots a new save can use.
    CorruptCount   uint32      // Saves left out because their block chain is broken.
    Entries        []CardEntry // Live saves, in directory order.
    CorruptEntries []CardEntry // The left-out saves the card still names; Blocks is 0.
}

type CardEntry struct {
    Name       string // As stored on the card, e.g. "BASLUSP01041USCHRO00".
    OwnerID    string // The game id the save carries, as Extract reports it: PS1 and PS2
                      //   "SLUS-01041", GameCube "47465A45". "" when the format has none.
    Blocks     uint32 // In the card's own block size.
    FirstBlock uint32
}
```

### Repairing a damaged card

When Collect returns `ErrDamaged` for a card holding a corrupt save, pass
the file the error names to `RepairCard`. It fixes what the card's own
records prove and reports the rest; it writes nothing. If the user agrees,
keep the original, write `Data` back, and collect again. What each format
repairs is in [sync](../sync.md#damaged-files).

```go
sigil.RepairCard(
    path string,        // required. The card file.
) (*CardRepair, error)  // What ListCard returns for a file that isn't a card.

type CardRepair struct {
    Format  CardFormat         // As CardListing has it.
    Data    []byte             // The whole card with every repair applied, in the form it was read;
                               //   nil when nothing was repaired.
    Entries []CardRepairEntry  // Everything damaged, repaired or not.
}

type CardRepairEntry struct {
    Name       string     // The save, as CorruptEntries names it; "" for the card's own structures.
    OwnerID    string
    FirstBlock uint32
    Damage     CardDamage // CardDamageChainUnwritten, CardDamageCopyDamaged (repairable), or
                          //   CardDamageChain, ChainBroken, SizeMismatch, BlocksShared,
                          //   BlocksInUse, ChecksumMismatch, Unverifiable.
    Repaired   bool
}
```

## Helpers

```go
sigil.ContentStem(contentPath string) string             // Stem the save is named after.
sigil.LayoutSubdirs(core string) []string                // Subfolders the core writes into.
sigil.Layouts(platform string) ([]Layout, error)         // Layout rows, their options and region
                                                         //   option; "" for all.
sigil.ListSaveRoot(root, core string) ([]string, error)  // Below root too, where a layout with
                                                         //   profiles has its base.
sigil.SaveBase(core, path string) (base, profile string, err error)   // The base and profile for a path.
sigil.ListProfiles(core, saveRoot string) ([]Profile, error)   // The emulator's profiles;
                                                                //   ErrUnsupportedFormat without profiles.
sigil.PlatformFromSlug(slug string) Platform             // PlatformAuto when unknown.
func (p Platform) Slug() string
sigil.LoadHeaderKeyFromProdKeys(path string) ([]byte, error)   // 32 bytes.
sigil.Version() string
```
