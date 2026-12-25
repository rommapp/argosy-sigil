// SPDX-License-Identifier: MPL-2.0
import 'dart:typed_data';

import 'bindings.g.dart';

/// The cart carries a real-time clock; a libretro frontend persists it as
/// `<stem>.rtc`.
const int featureRtc = SIGIL_FEATURE_RTC;

/// A Game Boy cart whose RAM is MBC2's 512 four-bit cells; collect and
/// restore convert between the forms emulators store it in.
const int featureMbc2 = SIGIL_FEATURE_MBC2;

/// The GBA save chip the ROM's Nintendo library id names; at most one is set.
const int featureGbaSram = SIGIL_FEATURE_GBA_SRAM;
const int featureGbaFlash = SIGIL_FEATURE_GBA_FLASH;
const int featureGbaFlash1m = SIGIL_FEATURE_GBA_FLASH1M;
const int featureGbaEeprom = SIGIL_FEATURE_GBA_EEPROM;

/// A Game Boy game that keeps scratch buffers in its RAM, which its save's
/// identity leaves out; at most one is set.
const int featureGbScratchGen1 = SIGIL_FEATURE_GB_SCRATCH_GEN1;
const int featureGbScratchGoldSilver = SIGIL_FEATURE_GB_SCRATCH_GOLD_SILVER;
const int featureGbScratchCrystal = SIGIL_FEATURE_GB_SCRATCH_CRYSTAL;

/// The saves a Switch game's control data declares, read with prod.keys.
/// [featureSavesDeclared] says it was read; without it nothing is known.
/// [featureAccountSave] is a save per user, [featureDeviceSave] one every
/// user of the console shares; a game can declare both.
const int featureSavesDeclared = SIGIL_FEATURE_SAVES_DECLARED;
const int featureAccountSave = SIGIL_FEATURE_ACCOUNT_SAVE;
const int featureDeviceSave = SIGIL_FEATURE_DEVICE_SAVE;

/// Whether the id came from the file's contents or from its name.
enum SigilSource {
  binary(sigil_source.SIGIL_SOURCE_BINARY),
  filename(sigil_source.SIGIL_SOURCE_FILENAME),
  id(sigil_source.SIGIL_SOURCE_ID);

  const SigilSource(this.code);
  final int code;

  static SigilSource fromCode(int code) => values.firstWhere((s) => s.code == code, orElse: () => binary);
}

/// How the platform applies the save id; docs/identification.md, "usage".
enum SigilUsage {
  folderExact(sigil_usage.SIGIL_USAGE_FOLDER_EXACT),
  folderPrefix(sigil_usage.SIGIL_USAGE_FOLDER_PREFIX),
  fileExact(sigil_usage.SIGIL_USAGE_FILE_EXACT),
  filePrefix(sigil_usage.SIGIL_USAGE_FILE_PREFIX),
  folderSplit(sigil_usage.SIGIL_USAGE_FOLDER_SPLIT);

  const SigilUsage(this.code);
  final int code;

  static SigilUsage fromCode(int code) => values.firstWhere((u) => u.code == code, orElse: () => folderExact);
}

/// The CNMT content-meta type of a Switch dump.
enum SigilSwitchContentType {
  unknown(sigil_switch_content_type.SIGIL_SWITCH_CONTENT_UNKNOWN),
  application(sigil_switch_content_type.SIGIL_SWITCH_CONTENT_APPLICATION),
  patch(sigil_switch_content_type.SIGIL_SWITCH_CONTENT_PATCH),
  addon(sigil_switch_content_type.SIGIL_SWITCH_CONTENT_ADDON);

  const SigilSwitchContentType(this.code);
  final int code;

  static SigilSwitchContentType fromCode(int code) => values.firstWhere((t) => t.code == code, orElse: () => unknown);
}

/// The archive shape a save unit travels in; docs/save-units.md.
enum SigilSaveShape {
  none(sigil_save_shape.SIGIL_SAVE_SHAPE_NONE),
  single(sigil_save_shape.SIGIL_SAVE_SHAPE_SINGLE),
  multi(sigil_save_shape.SIGIL_SAVE_SHAPE_MULTI),
  folder(sigil_save_shape.SIGIL_SAVE_SHAPE_FOLDER);

  const SigilSaveShape(this.code);
  final int code;

  static SigilSaveShape fromCode(int code) => values.firstWhere((s) => s.code == code, orElse: () => none);
}

/// What a member is to its unit.
enum SigilSaveRole {
  primary(sigil_save_role.SIGIL_SAVE_ROLE_PRIMARY),
  sidecar(sigil_save_role.SIGIL_SAVE_ROLE_SIDECAR),
  rtc(sigil_save_role.SIGIL_SAVE_ROLE_RTC);

  const SigilSaveRole(this.code);
  final int code;

  static SigilSaveRole fromCode(int code) => values.firstWhere((r) => r.code == code, orElse: () => sidecar);
}

/// Whose a save is on an emulator that keeps saves per user profile.
enum SigilSaveArea {
  none(sigil_save_area.SIGIL_SAVE_AREA_NONE),
  account(sigil_save_area.SIGIL_SAVE_AREA_ACCOUNT),
  device(sigil_save_area.SIGIL_SAVE_AREA_DEVICE);

  const SigilSaveArea(this.code);
  final int code;

  static SigilSaveArea fromCode(int code) => values.firstWhere((a) => a.code == code, orElse: () => none);
}

/// The file format a memory card was read from.
enum SigilCardFormat {
  unknown(sigil_card_format.SIGIL_CARD_FORMAT_UNKNOWN),
  ps1Raw(sigil_card_format.SIGIL_CARD_FORMAT_PS1_RAW),
  ps1Gme(sigil_card_format.SIGIL_CARD_FORMAT_PS1_GME),
  ps1Vmp(sigil_card_format.SIGIL_CARD_FORMAT_PS1_VMP),
  ps2(sigil_card_format.SIGIL_CARD_FORMAT_PS2),
  gamecubeRaw(sigil_card_format.SIGIL_CARD_FORMAT_GAMECUBE_RAW),
  dreamcastVmu(sigil_card_format.SIGIL_CARD_FORMAT_DREAMCAST_VMU),
  saturnBackup(sigil_card_format.SIGIL_CARD_FORMAT_SATURN_BACKUP),
  segacdBram(sigil_card_format.SIGIL_CARD_FORMAT_SEGACD_BRAM);

  const SigilCardFormat(this.code);
  final int code;

  static SigilCardFormat fromCode(int code) => values.firstWhere((f) => f.code == code, orElse: () => unknown);
}

/// What is wrong with a damaged save or card structure.
enum SigilCardDamage {
  chain(sigil_card_damage.SIGIL_CARD_DAMAGE_CHAIN),
  chainUnwritten(sigil_card_damage.SIGIL_CARD_DAMAGE_CHAIN_UNWRITTEN),
  chainBroken(sigil_card_damage.SIGIL_CARD_DAMAGE_CHAIN_BROKEN),
  sizeMismatch(sigil_card_damage.SIGIL_CARD_DAMAGE_SIZE_MISMATCH),
  blocksShared(sigil_card_damage.SIGIL_CARD_DAMAGE_BLOCKS_SHARED),
  blocksInUse(sigil_card_damage.SIGIL_CARD_DAMAGE_BLOCKS_IN_USE),
  checksumMismatch(sigil_card_damage.SIGIL_CARD_DAMAGE_CHECKSUM_MISMATCH),
  unverifiable(sigil_card_damage.SIGIL_CARD_DAMAGE_UNVERIFIABLE),
  copyDamaged(sigil_card_damage.SIGIL_CARD_DAMAGE_COPY_DAMAGED);

  const SigilCardDamage(this.code);
  final int code;

  static SigilCardDamage fromCode(int code) => values.firstWhere((d) => d.code == code, orElse: () => chain);
}

/// A successful extraction, or one rebuilt from stored columns with
/// [SigilResult.persisted].
class SigilResult {
  const SigilResult({
    required this.titleId,
    required this.rawSerial,
    required this.saveId,
    required this.platformSlug,
    required this.source,
    required this.usage,
    required this.experimental,
    required this.switchContentType,
    required this.titleVersion,
    required this.features,
    this.n64Header = '',
    this.n64Md5 = '',
    this.n64Md5N64 = '',
    this.n64Goodname = '',
    this.n64Sha256 = '',
    this.n64Gopher64Name = '',
    this.xboxSignatureKey = '',
    this.headerTitle = '',
    this.genesisRamType = 0,
    this.genesisRamStart = 0,
    this.genesisRamEnd = 0,
    this.discNumber = 0,
    this.discCount = 0,
  });

  /// A result rebuilt from stored columns, or built for a platform that has
  /// no title id. [platformSlug] selects the save layout. [rawSerial] names
  /// pcsx_rearmed's per-disc cards, which follow the boot file as written;
  /// the `n64*` fields name the standalone N64 emulators' saves and
  /// [xboxSignatureKey] signs Xbox ones. [headerTitle] tells apart Dreamcast,
  /// Saturn and Sega CD discs that share a product number. The `genesisRam*`
  /// fields give a Genesis cart's backup RAM, which Pizza Boy SC's saves need.
  factory SigilResult.persisted({
    required String platformSlug,
    required String titleId,
    required String saveId,
    required int features,
    String rawSerial = '',
    String n64Header = '',
    String n64Md5 = '',
    String n64Md5N64 = '',
    String n64Goodname = '',
    String n64Sha256 = '',
    String n64Gopher64Name = '',
    String xboxSignatureKey = '',
    String headerTitle = '',
    int genesisRamType = 0,
    int genesisRamStart = 0,
    int genesisRamEnd = 0,
  }) =>
      SigilResult(
        titleId: titleId,
        rawSerial: rawSerial,
        saveId: saveId,
        platformSlug: platformSlug,
        source: SigilSource.binary,
        usage: SigilUsage.folderExact,
        experimental: false,
        switchContentType: SigilSwitchContentType.unknown,
        titleVersion: 0,
        features: features,
        n64Header: n64Header,
        n64Md5: n64Md5,
        n64Md5N64: n64Md5N64,
        n64Goodname: n64Goodname,
        n64Sha256: n64Sha256,
        n64Gopher64Name: n64Gopher64Name,
        xboxSignatureKey: xboxSignatureKey,
        headerTitle: headerTitle,
        genesisRamType: genesisRamType,
        genesisRamStart: genesisRamStart,
        genesisRamEnd: genesisRamEnd,
      );

  /// The game's id. A Switch update or DLC gives the id of its game; "" on
  /// gb, gbc, gba and snes.
  final String titleId;

  /// The id as found in the binary; a Switch update's or DLC's own id.
  final String rawSerial;

  /// The on-disk name the emulator keys the save by; "" on gb, gbc, gba and
  /// snes.
  final String saveId;
  final String platformSlug;
  final SigilSource source;
  final SigilUsage usage;

  /// The extractor is unverified against real-world samples.
  final bool experimental;
  final SigilSwitchContentType switchContentType;

  /// Switch only: the content's version from its CNMT.
  final int titleVersion;

  /// `feature*` bits.
  final int features;

  /// N64 only: the cart's name, "" when it isn't plain ASCII.
  final String n64Header;

  /// N64 only: the ROM's MD5 in .z64 byte order, uppercase.
  final String n64Md5;

  /// N64 only: the ROM's MD5 in .n64 byte order, as Project64 hashes it.
  final String n64Md5N64;

  /// mupen64plus's goodname for the ROM, as mupen64plus-core holds it: the
  /// GoodName from mupen64plus.ini, or for a ROM the database lacks the
  /// header name followed by " (unknown rom)". [extract] leaves it ""; set it
  /// to let restore name a mupen64plus save no file is there for yet.
  final String n64Goodname;

  /// N64 only: the ROM's SHA-256 in .z64 byte order, uppercase, as Gopher64
  /// hashes it.
  final String n64Sha256;

  /// N64 only: the name Gopher64 puts before that hash in a save's file name.
  final String n64Gopher64Name;

  /// Xbox only: the disc's key for the game's saves, 32 uppercase hex digits.
  /// Moving signed saves between emulators that sign differently needs it;
  /// store it with the result.
  final String xboxSignatureKey;

  /// Dreamcast, Saturn and Sega CD: the game's name as the disc header spells
  /// it. Unrelated discs can share a product number; [titleId] with
  /// [headerTitle] tells them apart.
  final String headerTitle;

  /// Genesis only: the ROM header's backup RAM type, the bytes at 0x1B2 and
  /// 0x1B3; 0 when the header has no RAM entry. Pizza Boy SC keeps a save in
  /// a form it decides; pass the result to its collect and restore.
  final int genesisRamType;

  /// Genesis only: the backup RAM's first address as the header writes it.
  final int genesisRamStart;

  /// Genesis only: the backup RAM's last address as the header writes it.
  final int genesisRamEnd;

  /// Which disc of its set this is, counted from 1, as the disc's header
  /// says; 0 when it doesn't say. Saturn, Dreamcast, GameCube and Wii.
  final int discNumber;

  /// How many discs the set has, as the disc's header says; 0 when it
  /// doesn't say. Saturn and Dreamcast.
  final int discCount;

  /// The cart carries a real-time clock.
  bool get hasRtc => features & featureRtc != 0;
}

/// One file of a save unit. [path] is relative to the save root; [entry] is
/// its archive name. [area] says whose it is on an emulator that keeps saves
/// per user profile.
class SigilSaveMember {
  const SigilSaveMember({
    required this.path,
    required this.entry,
    required this.role,
    required this.present,
    this.area = SigilSaveArea.none,
  });

  final String path;
  final String entry;
  final SigilSaveRole role;
  final bool present;
  final SigilSaveArea area;
}

/// A user profile the emulator lists. [id] is how its save folder is named;
/// [name] is the nickname, "" when the emulator keeps none.
class SigilProfile {
  const SigilProfile({required this.id, required this.name});

  final String id;
  final String name;
}

/// A core option a layout reads. [values] is empty for a free-form value.
/// [defaultValue] is the value an absent option counts as, "" when the
/// layout's files need it set.
class SigilLayoutOption {
  const SigilLayoutOption({required this.key, required this.values, required this.defaultValue});

  final String key;
  final List<String> values;
  final String defaultValue;
}

/// One layout row. [id] is what collect and restore take as `core`;
/// [platform] is "" for a row that applies to any platform. [regionOption]
/// names the option that picks a shared file by the disc's region, or "".
/// [profiles] is true when an account save needs a user profile;
/// [needsExisting] when restore can name a new file only after one of the
/// game's files already there, or the emulator's save index.
class SigilLayout {
  const SigilLayout({
    required this.id,
    required this.platform,
    required this.options,
    required this.regionOption,
    required this.profiles,
    required this.needsExisting,
  });

  final String id;
  final String platform;
  final List<SigilLayoutOption> options;
  final String regionOption;
  final bool profiles;
  final bool needsExisting;
}

/// A file under the save root the layout would take with other option
/// values: a save kept under another mode or by an older build of the core.
/// Passing [options] takes it. [shared] marks a file every game shares, as
/// in [SigilSaveUnit.unkeyed].
class SigilSaveAlternate {
  const SigilSaveAlternate({required this.path, required this.shared, required this.options});

  final String path;
  final bool shared;
  final Map<String, String> options;
}

/// Every file under a save root that belongs to one game, and the hashes
/// RomM computes for it.
class SigilSaveUnit {
  const SigilSaveUnit({
    required this.key,
    required this.shape,
    required this.members,
    required this.expected,
    required this.unkeyed,
    required this.artifact,
    required this.contentHash,
    required this.identityHash,
    this.alternates = const [],
  });

  /// The stem, or the save id for folder layouts.
  final String key;
  final SigilSaveShape shape;

  /// The files present, in archive order.
  final List<SigilSaveMember> members;

  /// The files the core should have written but has not: every applicable
  /// primary, plus the rtc file when the cart has a clock.
  final List<SigilSaveMember> expected;

  /// Root files every game shares. Never bundle them.
  final List<String> unkeyed;

  /// The file name the unit travels under.
  final String artifact;

  /// RomM's content_hash of the artifact; "" until [hashSaves].
  final String contentHash;

  /// The same over the saves alone, leaving out the clock file; "" until
  /// [hashSaves].
  final String identityHash;

  /// Listed files other option values would take.
  final List<SigilSaveAlternate> alternates;

  SigilSaveUnit withHashes(String contentHash, String identityHash) => SigilSaveUnit(
        key: key,
        shape: shape,
        members: members,
        expected: expected,
        unkeyed: unkeyed,
        artifact: artifact,
        contentHash: contentHash,
        identityHash: identityHash,
        alternates: alternates,
      );
}

/// One save on a memory card. [ownerId] is the game id it carries, as
/// extract reports it, or "" when the format has none. [blocks] is in the
/// card's own block size.
class SigilCardEntry {
  const SigilCardEntry({required this.name, required this.ownerId, required this.blocks, required this.firstBlock});

  final String name;
  final String ownerId;
  final int blocks;
  final int firstBlock;
}

/// The saves on a memory card and the space left on it. [corruptEntries]
/// are the saves left out as corrupt that the card still names, with
/// blocks 0.
class SigilCardListing {
  const SigilCardListing({
    required this.format,
    required this.totalBlocks,
    required this.freeBlocks,
    required this.freeSlots,
    required this.corruptCount,
    required this.entries,
    required this.corruptEntries,
  });

  final SigilCardFormat format;
  final int totalBlocks;
  final int freeBlocks;
  final int freeSlots;
  final int corruptCount;
  final List<SigilCardEntry> entries;
  final List<SigilCardEntry> corruptEntries;
}

/// One damaged item on a card. [name] is the save as
/// [SigilCardListing.corruptEntries] names it, "" for the card's own
/// structures. [repaired] says whether [SigilCardRepair.data] holds the fix.
class SigilCardRepairEntry {
  const SigilCardRepairEntry({
    required this.name,
    required this.ownerId,
    required this.firstBlock,
    required this.damage,
    required this.repaired,
  });

  final String name;
  final String ownerId;
  final int firstBlock;
  final SigilCardDamage damage;
  final bool repaired;
}

/// What [repairCard] found. [data] is the whole card with every repair
/// applied, in the form it was read, or null when nothing was repaired.
class SigilCardRepair {
  const SigilCardRepair({required this.format, required this.data, required this.entries});

  final SigilCardFormat format;
  final Uint8List? data;
  final List<SigilCardRepairEntry> entries;
}

/// A game whose saves this game reads, as a sequel reads its prequel's. On a
/// card platform collect carries its saves in the game's unit; on a volume
/// platform the save-name table tells its saves on a shared volume from
/// unclaimed ones.
class SigilCompanion {
  const SigilCompanion({required this.gameIds});

  final List<String> gameIds;
}

/// An id on the game's own card that is neither the game's nor a
/// companion's, with the count of saves that carry it.
class SigilOtherId {
  const SigilOtherId({required this.id, required this.saves});

  final String id;
  final int saves;
}

/// What collect or restore produced. Store [state] and pass it to the next
/// call for this game. Restore describes the unit as received: its
/// [contentHash] and [shape], with [artifact] empty.
class SigilSyncResult {
  const SigilSyncResult({
    required this.artifact,
    required this.shape,
    required this.data,
    required this.contentHash,
    required this.identityHash,
    required this.changed,
    required this.state,
    required this.unowned,
    required this.unownedChanged,
    required this.restoreAgain,
    required this.otherIds,
    required this.profiles,
    required this.profile,
    required this.alternates,
    required this.hardcoreMarker,
    required this.makerProfile,
    required this.unitSize,
  });

  /// The file name the unit travels under.
  final String artifact;
  final SigilSaveShape shape;

  /// Collect: the unit to upload; null when the game has no saves.
  final Uint8List? data;

  /// RomM's content_hash of the unit.
  final String contentHash;

  /// A hash over the saves themselves, unmoved by timestamps and placement.
  final String identityHash;

  /// [identityHash] differs from the last sync.
  final bool changed;

  /// Store it once every upload succeeded; pass it back next time.
  final Uint8List state;

  /// Saturn, Sega CD, Dreamcast: the names of the saves on a shared volume no
  /// owner rule gives a game (docs/sync.md, "Unclaimed saves"). They stay on
  /// the volume. Pass them to `claimed` as they are.
  final List<String> unowned;

  /// Collect: the first this many of [unowned] are new or rewritten since
  /// the last collect saw their volume.
  final int unownedChanged;

  /// Collect: the saves the last restore wrote were overwritten, or it
  /// stopped with some of its files written. Restore again instead of
  /// uploading.
  final bool restoreAgain;

  /// Collect, card platforms: the ids on the game's own card that are
  /// neither the game's nor a companion's, each with its save count.
  final List<SigilOtherId> otherIds;

  /// Layouts with profiles: every profile the emulator lists.
  final List<SigilProfile> profiles;

  /// The profile whose saves were taken or written; "" for none.
  final String profile;

  /// Listed files other option values would take.
  final List<SigilSaveAlternate> alternates;

  /// Restore: the unit ended in the hardcore marker Argosy appended to
  /// uploads before it used sigil, which restore left out of the saves.
  final bool hardcoreMarker;

  /// Layouts with profiles: the profile the account saves' own records name
  /// as the one they were made under, as Xenia keeps it in a save's header;
  /// "" when they name none, or name different ones.
  final String makerProfile;

  /// Collect: the unit's length in bytes, [data]'s or the file `collectTo`
  /// wrote; for a `collectTo` that hashes only, its length with every file
  /// stored uncompressed. 0 when the game has no saves.
  final int unitSize;
}

/// A failure of the C library. [code] is its `SIGIL_ERR_*` value. After
/// collect or restore, [problem] names the save, unit member, files or
/// option at fault when the error has one, and [profiles] lists the
/// emulator's profiles on a layout with profiles.
class SigilException implements Exception {
  SigilException(this.code, this.message, {this.problem = '', this.profiles = const []});

  final int code;
  final String message;
  final String problem;
  final List<SigilProfile> profiles;

  @override
  String toString() => problem.isEmpty ? '$runtimeType: $message' : '$runtimeType: $message: $problem';
}

/// A bad call. After collect or restore, [problem] names an option the
/// emulator's files are named from that the call didn't pass, or passed
/// empty, and the emulator has no default for (xemu's `hdd_path`); it is ""
/// for any other bad call. Nothing was written.
class SigilInvalidArgException extends SigilException {
  SigilInvalidArgException(super.code, super.message, {super.problem, super.profiles});
}

/// A file couldn't be read or written, a file the listing holds won't open,
/// or a unit member's path would leave the save root. After a restore whose
/// write, read-back, rename or removal failed, [problem] names the file and
/// [state] is the state to store, as after a restore that succeeded.
class SigilIoException extends SigilException {
  SigilIoException(super.code, super.message, {super.problem, super.profiles, this.state});

  final Uint8List? state;
}

class SigilUnknownPlatformException extends SigilException {
  SigilUnknownPlatformException(super.code, super.message, {super.problem, super.profiles});
}

class SigilUnsupportedFormatException extends SigilException {
  SigilUnsupportedFormatException(super.code, super.message, {super.problem, super.profiles});
}

class SigilNotFoundException extends SigilException {
  SigilNotFoundException(super.code, super.message, {super.problem, super.profiles});
}

/// A Switch XCI or NSP needs keys, and its tickets name no game; or an Xbox
/// game's saves have to be signed again, and [problem] names what holds the
/// key the call lacks: `xbox_signature_key`, the result's field,
/// `eeprom_path`, the option, or `eeprom.bin`, the file.
class SigilNeedsKeyException extends SigilException {
  SigilNeedsKeyException(super.code, super.message, {super.problem, super.profiles});
}

/// An Xbox save has to be signed again and holds bytes no signature sigil
/// finds accounts for; [problem] names each such file, one per line. Pass
/// them in `claimed` once the user says to copy them as they are.
class SigilCryptoException extends SigilException {
  SigilCryptoException(super.code, super.message, {super.problem, super.profiles});
}

class SigilOomException extends SigilException {
  SigilOomException(super.code, super.message, {super.problem, super.profiles});
}

/// The saves on disk changed since the last sync; restore wrote nothing.
class SigilConflictException extends SigilException {
  SigilConflictException(super.code, super.message, {super.problem, super.profiles});
}

/// A save is in the way of a new one: Dolphin's GCI folder has no free name
/// for the save [problem] names, or the saves [problem] names, one per line,
/// on a shared Saturn, Sega CD or Dreamcast volume aren't the game's but have
/// a unit save's name. Ask the user whether each is the game's and restore
/// again with them in `claimed`.
class SigilExistsException extends SigilException {
  SigilExistsException(super.code, super.message, {super.problem, super.profiles});
}

/// The saves don't fit; [problem] names the save that didn't and
/// [blocksShort] the blocks it lacked (0 when the free blocks were there but
/// a directory slot or a Dreamcast game file's starting blocks weren't).
class SigilNoSpaceException extends SigilException {
  SigilNoSpaceException(super.code, super.message, {super.problem, super.profiles, this.blocksShort = 0});

  final int blocksShort;
}

/// A shared volume, named in [problem], changed since the last collect or
/// restore saw it; restore wrote nothing. A volume the state has no record
/// of is taken as it stands and never refuses this way.
class SigilUncollectedException extends SigilException {
  SigilUncollectedException(super.code, super.message, {super.problem, super.profiles});
}

/// A file the saves are in is damaged; [problem] names it. `repair: true`
/// rebuilds it where sigil can; a card sigil can't read at all stays
/// refused.
class SigilDamagedException extends SigilException {
  SigilDamagedException(super.code, super.message, {super.problem, super.profiles});
}

/// A carried save, named in [problem], belongs to another region than the
/// game.
class SigilRegionException extends SigilException {
  SigilRegionException(super.code, super.message, {super.problem, super.profiles});
}

/// The unit holds a volume or member, named in [problem], that has no file
/// to go in: the emulator's settings keep none, no profile is there for an
/// account save, or the folder lies outside the save root. Restore wrote
/// nothing.
class SigilNoTargetException extends SigilException {
  SigilNoTargetException(super.code, super.message, {super.problem, super.profiles});
}

/// More than one file could be the card the emulator uses, more than one
/// profile and none picked, more than one emulator folder under the save
/// root, or the options make one file two of the game's volumes; [problem] names them, one per line, and [profiles] lists the
/// profiles. Nothing was written. When you don't know which profile the
/// user plays as, ask them from [profiles] (or [listProfiles]) and pass
/// `profile`.
class SigilAmbiguousException extends SigilException {
  SigilAmbiguousException(super.code, super.message, {super.problem, super.profiles});
}

/// The keys given don't open this content: the key file lacks the key for
/// its key generation, or its header key is wrong.
class SigilKeysIncompatibleException extends SigilException {
  SigilKeysIncompatibleException(super.code, super.message, {super.problem, super.profiles});
}
