// SPDX-License-Identifier: MPL-2.0

// Package sigil derives the platform-native title ID from a ROM file and
// resolves the save unit an emulator keeps for it.
package sigil

/*
#cgo CFLAGS: -I${SRCDIR}/../../include -D_FILE_OFFSET_BITS=64
#cgo LDFLAGS: -L${SRCDIR}/../../build -lsigil -lsigil_chdr -lsigil_zstd -lsigil_zlib -lsigil_lzma -lsigil_aes

#include <stdlib.h>
#include "sigil.h"

extern int sigilGoUnitFileWriteAt(void *ctx, uint64_t offset, void *data, size_t len);
*/
import "C"

import (
	"errors"
	"fmt"
	"os"
	"runtime/cgo"
	"sort"
	"unsafe"
)

// Platform identifies a console platform.
type Platform int

const (
	PlatformAuto      Platform = C.SIGIL_PLATFORM_AUTO
	PlatformPSP       Platform = C.SIGIL_PLATFORM_PSP
	PlatformPSX       Platform = C.SIGIL_PLATFORM_PSX
	PlatformPS2       Platform = C.SIGIL_PLATFORM_PS2
	PlatformPSVita    Platform = C.SIGIL_PLATFORM_PSVITA
	PlatformSwitch    Platform = C.SIGIL_PLATFORM_SWITCH
	Platform3DS       Platform = C.SIGIL_PLATFORM_3DS
	PlatformWii       Platform = C.SIGIL_PLATFORM_WII
	PlatformWiiU      Platform = C.SIGIL_PLATFORM_WIIU
	PlatformGameCube  Platform = C.SIGIL_PLATFORM_GAMECUBE
	PlatformPS3       Platform = C.SIGIL_PLATFORM_PS3
	PlatformXbox360   Platform = C.SIGIL_PLATFORM_XBOX360
	PlatformDreamcast Platform = C.SIGIL_PLATFORM_DREAMCAST
	PlatformXbox      Platform = C.SIGIL_PLATFORM_XBOX
	PlatformGB        Platform = C.SIGIL_PLATFORM_GB
	PlatformGBC       Platform = C.SIGIL_PLATFORM_GBC
	PlatformSNES      Platform = C.SIGIL_PLATFORM_SNES
	PlatformN64       Platform = C.SIGIL_PLATFORM_N64
	PlatformGBA       Platform = C.SIGIL_PLATFORM_GBA
	PlatformSaturn    Platform = C.SIGIL_PLATFORM_SATURN
	PlatformSegaCD    Platform = C.SIGIL_PLATFORM_SEGACD
	PlatformGenesis   Platform = C.SIGIL_PLATFORM_GENESIS
	PlatformPS4       Platform = C.SIGIL_PLATFORM_PS4
)

// FeatureRTC marks a cart with a real-time clock; a libretro frontend
// persists it beside the save as <stem>.rtc.
const FeatureRTC uint32 = C.SIGIL_FEATURE_RTC

// FeatureMBC2 marks a Game Boy cart whose RAM is MBC2's 512 four-bit cells;
// collect and restore convert between the forms emulators store it in.
const FeatureMBC2 uint32 = C.SIGIL_FEATURE_MBC2

// The GBA save chip the ROM's Nintendo library id names; at most one is set.
// Collect and restore take a save's size from it when the emulator padded
// the file.
const (
	FeatureGBASRAM    uint32 = C.SIGIL_FEATURE_GBA_SRAM
	FeatureGBAFlash   uint32 = C.SIGIL_FEATURE_GBA_FLASH
	FeatureGBAFlash1M uint32 = C.SIGIL_FEATURE_GBA_FLASH1M
	FeatureGBAEEPROM  uint32 = C.SIGIL_FEATURE_GBA_EEPROM
)

// A Game Boy game that keeps scratch buffers in its RAM, which its save's
// identity leaves out; at most one is set.
const (
	FeatureGBScratchGen1       uint32 = C.SIGIL_FEATURE_GB_SCRATCH_GEN1
	FeatureGBScratchGoldSilver uint32 = C.SIGIL_FEATURE_GB_SCRATCH_GOLD_SILVER
	FeatureGBScratchCrystal    uint32 = C.SIGIL_FEATURE_GB_SCRATCH_CRYSTAL
)

// The saves a Switch game's control data declares, read with prod.keys.
// FeatureSavesDeclared says it was read; without it nothing is known.
// FeatureAccountSave is a save per user, FeatureDeviceSave one every user of
// the console shares; a game can declare both.
const (
	FeatureSavesDeclared uint32 = C.SIGIL_FEATURE_SAVES_DECLARED
	FeatureAccountSave   uint32 = C.SIGIL_FEATURE_ACCOUNT_SAVE
	FeatureDeviceSave    uint32 = C.SIGIL_FEATURE_DEVICE_SAVE
)

// Slug returns the canonical string slug for this platform.
func (p Platform) Slug() string {
	return C.GoString(C.sigil_platform_to_slug(C.sigil_platform(p)))
}

func (p Platform) String() string { return p.Slug() }

// PlatformFromSlug parses a slug; unknown slugs return PlatformAuto.
func PlatformFromSlug(slug string) Platform {
	cs := C.CString(slug)
	defer C.free(unsafe.Pointer(cs))
	return Platform(C.sigil_platform_from_slug(cs))
}

// Source says where a result's id came from: the file's contents, its name,
// or the caller (ResultFromID).
type Source int

const (
	SourceBinary   Source = C.SIGIL_SOURCE_BINARY
	SourceFilename Source = C.SIGIL_SOURCE_FILENAME
	SourceID       Source = C.SIGIL_SOURCE_ID
)

func (s Source) String() string {
	switch s {
	case SourceBinary:
		return "binary"
	case SourceFilename:
		return "filename"
	case SourceID:
		return "id"
	default:
		return fmt.Sprintf("Source(%d)", int(s))
	}
}

// Usage classifies how the platform uses the save ID for save artifacts;
// see docs/identification.md, "usage".
type Usage int

const (
	UsageFolderExact  Usage = C.SIGIL_USAGE_FOLDER_EXACT
	UsageFolderPrefix Usage = C.SIGIL_USAGE_FOLDER_PREFIX
	UsageFileExact    Usage = C.SIGIL_USAGE_FILE_EXACT
	UsageFilePrefix   Usage = C.SIGIL_USAGE_FILE_PREFIX
	UsageFolderSplit  Usage = C.SIGIL_USAGE_FOLDER_SPLIT
)

func (u Usage) String() string {
	switch u {
	case UsageFolderExact:
		return "folder-exact"
	case UsageFolderPrefix:
		return "folder-prefix"
	case UsageFileExact:
		return "file-exact"
	case UsageFilePrefix:
		return "file-prefix"
	case UsageFolderSplit:
		return "folder-split"
	default:
		return fmt.Sprintf("Usage(%d)", int(u))
	}
}

// SwitchContentType is the CNMT content-meta type of a Switch dump.
type SwitchContentType int

const (
	SwitchContentUnknown     SwitchContentType = C.SIGIL_SWITCH_CONTENT_UNKNOWN
	SwitchContentApplication SwitchContentType = C.SIGIL_SWITCH_CONTENT_APPLICATION
	SwitchContentPatch       SwitchContentType = C.SIGIL_SWITCH_CONTENT_PATCH
	SwitchContentAddon       SwitchContentType = C.SIGIL_SWITCH_CONTENT_ADDON
)

func (c SwitchContentType) String() string {
	switch c {
	case SwitchContentApplication:
		return "application"
	case SwitchContentPatch:
		return "patch"
	case SwitchContentAddon:
		return "addon"
	default:
		return "unknown"
	}
}

// Result is a successful extraction.
type Result struct {
	TitleID           string
	RawSerial         string
	SaveID            string
	Platform          Platform
	PlatformSlug      string
	Source            Source
	Usage             Usage
	Experimental      bool
	SwitchContentType SwitchContentType
	TitleVersion      uint32
	Features          uint32
	// N64 only: the header name ("" when not plain ASCII) and the ROM's MD5
	// in .z64 and .n64 byte order, uppercase. Standalone N64 emulators name
	// saves from them; store them with the result.
	N64Header string
	N64MD5    string
	N64MD5N64 string
	// N64SHA256 is the ROM's SHA-256 in .z64 byte order, uppercase, and
	// N64Gopher64Name the name Gopher64 puts before it in a save's file
	// name. Gopher64 names saves from them; store them with the result.
	N64SHA256       string
	N64Gopher64Name string
	// N64GoodName is the ROM's goodname as mupen64plus-core holds it: the
	// GoodName from mupen64plus.ini, or for a ROM the database lacks the
	// header name followed by " (unknown rom)". Extract leaves it empty; set
	// it to let restore name a mupen64plus save no file is there for yet.
	N64GoodName string
	// Xbox only: the disc's key for the game's saves, 32 uppercase hex digits.
	// Moving signed saves between emulators that sign differently needs it;
	// store it with the result.
	XboxSignatureKey string
	// Dreamcast, Saturn and Sega CD: the game's name as the disc header
	// spells it. Unrelated discs can share a product number; TitleID with
	// HeaderTitle tells them apart.
	HeaderTitle string
	// Genesis only: the ROM header's backup RAM entry as it is written, the
	// type (the bytes at 0x1B2 and 0x1B3) and the first and last addresses;
	// 0 when the header has no RAM entry. Pizza Boy SC keeps a save in a
	// form these decide; pass the result to its collect and restore.
	GenesisRAMType  uint32
	GenesisRAMStart uint32
	GenesisRAMEnd   uint32
	// Which disc of its set this is, counted from 1, and how many discs the
	// set has, as the disc's header says; 0 when it doesn't say. Saturn and
	// Dreamcast give both, GameCube and Wii the number alone.
	DiscNumber uint32
	DiscCount  uint32
}

// HasRTC reports whether the cart carries a real-time clock.
func (r *Result) HasRTC() bool { return r.Features&FeatureRTC != 0 }

// PersistedResult rebuilds a result from stored columns, or builds one for
// a platform that has no title id. platformSlug selects the save layout.
// Set RawSerial on the result as well where it was stored: pcsx_rearmed's
// per-disc cards follow the boot file as written. Set the N64 fields the
// same way: the standalone N64 emulators name saves from them.
func PersistedResult(platformSlug, titleID, saveID string, features uint32) *Result {
	return &Result{
		TitleID:      titleID,
		SaveID:       saveID,
		Platform:     PlatformFromSlug(platformSlug),
		PlatformSlug: platformSlug,
		Features:     features,
	}
}

// Options controls extraction behavior. Zero value is valid.
type Options struct {
	SwitchHeaderKey         []byte // 32 bytes; wins over path/blob if set
	SwitchProdKeysPath      string
	SwitchProdKeysBlob      []byte
	DisableFilenameFallback bool
	Allow3DSHomebrew        bool
}

// sigilError is the library's own message for code rc.
func sigilError(rc C.int) error {
	return errors.New("sigil: " + C.GoString(C.sigil_strerror(rc)))
}

var (
	ErrInvalidArg        = sigilError(C.SIGIL_ERR_INVALID_ARG)
	ErrIO                = sigilError(C.SIGIL_ERR_IO)
	ErrUnknownPlatform   = sigilError(C.SIGIL_ERR_UNKNOWN_PLATFORM)
	ErrUnsupportedFormat = sigilError(C.SIGIL_ERR_UNSUPPORTED_FORMAT)
	ErrNotFound          = sigilError(C.SIGIL_ERR_NOT_FOUND)
	ErrNeedsKey          = sigilError(C.SIGIL_ERR_NEEDS_KEY)
	ErrCrypto            = sigilError(C.SIGIL_ERR_CRYPTO)
	ErrOOM               = sigilError(C.SIGIL_ERR_OOM)
	ErrConflict          = sigilError(C.SIGIL_ERR_CONFLICT)
	ErrExists            = sigilError(C.SIGIL_ERR_EXISTS)
	ErrNoSpace           = sigilError(C.SIGIL_ERR_NO_SPACE)
	ErrUncollected       = sigilError(C.SIGIL_ERR_UNCOLLECTED)
	ErrDamaged           = sigilError(C.SIGIL_ERR_DAMAGED)
	ErrRegion            = sigilError(C.SIGIL_ERR_REGION)
	ErrNoTarget          = sigilError(C.SIGIL_ERR_NO_TARGET)
	ErrAmbiguous         = sigilError(C.SIGIL_ERR_AMBIGUOUS)
	ErrKeysIncompatible  = sigilError(C.SIGIL_ERR_KEYS_INCOMPATIBLE)
)

func errFromCode(rc C.int) error {
	switch rc {
	case C.SIGIL_OK:
		return nil
	case C.SIGIL_ERR_INVALID_ARG:
		return ErrInvalidArg
	case C.SIGIL_ERR_IO:
		return ErrIO
	case C.SIGIL_ERR_UNKNOWN_PLATFORM:
		return ErrUnknownPlatform
	case C.SIGIL_ERR_UNSUPPORTED_FORMAT:
		return ErrUnsupportedFormat
	case C.SIGIL_ERR_NOT_FOUND:
		return ErrNotFound
	case C.SIGIL_ERR_NEEDS_KEY:
		return ErrNeedsKey
	case C.SIGIL_ERR_CRYPTO:
		return ErrCrypto
	case C.SIGIL_ERR_OOM:
		return ErrOOM
	case C.SIGIL_ERR_CONFLICT:
		return ErrConflict
	case C.SIGIL_ERR_EXISTS:
		return ErrExists
	case C.SIGIL_ERR_NO_SPACE:
		return ErrNoSpace
	case C.SIGIL_ERR_UNCOLLECTED:
		return ErrUncollected
	case C.SIGIL_ERR_DAMAGED:
		return ErrDamaged
	case C.SIGIL_ERR_REGION:
		return ErrRegion
	case C.SIGIL_ERR_NO_TARGET:
		return ErrNoTarget
	case C.SIGIL_ERR_AMBIGUOUS:
		return ErrAmbiguous
	case C.SIGIL_ERR_KEYS_INCOMPATIBLE:
		return ErrKeysIncompatible
	default:
		return fmt.Errorf("sigil: error %d", int(rc))
	}
}

// LoadHeaderKeyFromProdKeys reads the 32-byte Switch header key from a
// prod.keys file.
func LoadHeaderKeyFromProdKeys(path string) ([]byte, error) {
	cpath := C.CString(path)
	defer C.free(unsafe.Pointer(cpath))
	out := (*C.uint8_t)(C.calloc(32, 1))
	defer C.free(unsafe.Pointer(out))
	if err := errFromCode(C.sigil_load_header_key_from_prod_keys(cpath, out)); err != nil {
		return nil, err
	}
	return C.GoBytes(unsafe.Pointer(out), 32), nil
}

// Extract reads the title ID from path. Pass PlatformAuto to sniff from
// the file extension. opts may be nil. An .m3u playlist of a disc platform
// gives its first disc's result. docs/quickstart-guides/go.md defines every input.
func Extract(path string, platform Platform, opts *Options) (*Result, error) {
	cpath := C.CString(path)
	defer C.free(unsafe.Pointer(cpath))
	coptions, release, err := cOptions(opts)
	if err != nil {
		return nil, err
	}
	defer release()

	var cresult C.sigil_result
	cresult.struct_version = C.SIGIL_RESULT_V7
	rc := C.sigil_extract_from_path(cpath, C.sigil_platform(platform), coptions, &cresult)
	if err := errFromCode(rc); err != nil {
		return nil, err
	}
	return resultOf(&cresult), nil
}

// ExtractDiscs gives one result per disc an .m3u playlist lists, in its
// order, and one result for any other path. The first is what Extract gives,
// and its error is returned. A later disc that can't be read gives a result
// with PlatformAuto and every id empty. Pass every non-empty TitleID in
// GameIDs.
func ExtractDiscs(path string, platform Platform, opts *Options) ([]*Result, error) {
	cpath := C.CString(path)
	defer C.free(unsafe.Pointer(cpath))
	coptions, release, err := cOptions(opts)
	if err != nil {
		return nil, err
	}
	defer release()

	var cdiscs *C.sigil_result
	var count C.size_t
	if err := errFromCode(C.sigil_extract_discs(cpath, C.sigil_platform(platform), coptions, &cdiscs, &count)); err != nil {
		return nil, err
	}
	defer C.sigil_discs_free(cdiscs)
	discs := unsafe.Slice(cdiscs, int(count))
	out := make([]*Result, len(discs))
	for i := range discs {
		out[i] = resultOf(&discs[i])
	}
	return out, nil
}

// cOptions builds opts on the C heap, since cgo forbids passing a Go struct
// that holds a Go pointer to another Go-allocated struct. Call release once
// the call that reads them returns.
func cOptions(opts *Options) (*C.sigil_options, func(), error) {
	coptions := (*C.sigil_options)(C.calloc(1, C.sizeof_sigil_options))
	coptions.struct_version = C.SIGIL_OPTIONS_V1

	var (
		csupport  *C.sigil_support
		ckeyBytes unsafe.Pointer
		ckeysPath *C.char
		ckeysBlob unsafe.Pointer
	)
	release := func() {
		C.free(unsafe.Pointer(coptions))
		if csupport != nil {
			C.free(unsafe.Pointer(csupport))
		}
		if ckeyBytes != nil {
			C.free(ckeyBytes)
		}
		if ckeysPath != nil {
			C.free(unsafe.Pointer(ckeysPath))
		}
		if ckeysBlob != nil {
			C.free(ckeysBlob)
		}
	}

	if opts != nil {
		if !opts.DisableFilenameFallback {
			coptions.flags |= C.SIGIL_FLAG_FILENAME_FALLBACK
		}
		if opts.Allow3DSHomebrew {
			coptions.flags |= C.SIGIL_FLAG_3DS_ALLOW_HOMEBREW
		}

		needSupport := len(opts.SwitchHeaderKey) > 0 ||
			opts.SwitchProdKeysPath != "" ||
			len(opts.SwitchProdKeysBlob) > 0
		if needSupport {
			csupport = (*C.sigil_support)(C.calloc(1, C.sizeof_sigil_support))
			csupport.struct_version = C.SIGIL_SUPPORT_V1

			if len(opts.SwitchHeaderKey) > 0 {
				if len(opts.SwitchHeaderKey) != 32 {
					release()
					return nil, nil, fmt.Errorf("sigil: SwitchHeaderKey must be 32 bytes, got %d", len(opts.SwitchHeaderKey))
				}
				ckeyBytes = C.CBytes(opts.SwitchHeaderKey)
				csupport.switch_header_key = (*C.uchar)(ckeyBytes)
			}
			if opts.SwitchProdKeysPath != "" {
				ckeysPath = C.CString(opts.SwitchProdKeysPath)
				csupport.switch_prod_keys_path = ckeysPath
			}
			if len(opts.SwitchProdKeysBlob) > 0 {
				ckeysBlob = C.CBytes(opts.SwitchProdKeysBlob)
				csupport.switch_prod_keys_text = (*C.char)(ckeysBlob)
				csupport.switch_prod_keys_text_len = C.size_t(len(opts.SwitchProdKeysBlob))
			}
			coptions.support = csupport
		}
	} else {
		coptions.flags = C.SIGIL_FLAG_FILENAME_FALLBACK
	}
	return coptions, release, nil
}

// ResultFromID gives the result for a game whose id is already known, such
// as a library's stored serial. gameID is the whole id in the form a file
// name carries it (SLUS-20152, ULUS10064, a 16-hex title id), or for Saturn
// and Sega CD the TitleID their disc gives, as written (T-17701G,
// G-6005-00). The result's
// Source is SourceID. ErrNotFound for an id the platform's pattern doesn't
// read in full, ErrUnknownPlatform for PlatformAuto.
func ResultFromID(platform Platform, gameID string) (*Result, error) {
	cid := C.CString(gameID)
	defer C.free(unsafe.Pointer(cid))

	var cresult C.sigil_result
	cresult.struct_version = C.SIGIL_RESULT_V7
	if err := errFromCode(C.sigil_result_from_id(C.sigil_platform(platform), cid, &cresult)); err != nil {
		return nil, err
	}
	return resultOf(&cresult), nil
}

func resultOf(cresult *C.sigil_result) *Result {
	return &Result{
		TitleID:           C.GoString(&cresult.title_id[0]),
		RawSerial:         C.GoString(&cresult.raw_serial[0]),
		SaveID:            C.GoString(&cresult.save_id[0]),
		Platform:          Platform(cresult.platform),
		PlatformSlug:      Platform(cresult.platform).Slug(),
		Source:            Source(cresult.source),
		Usage:             Usage(cresult.usage),
		Experimental:      cresult.experimental != 0,
		SwitchContentType: SwitchContentType(cresult.switch_content_type),
		TitleVersion:      uint32(cresult.title_version),
		Features:          uint32(cresult.features),
		N64Header:         C.GoString(&cresult.n64_header[0]),
		N64MD5:            C.GoString(&cresult.n64_md5[0]),
		N64MD5N64:         C.GoString(&cresult.n64_md5_n64[0]),
		N64SHA256:         C.GoString(&cresult.n64_sha256[0]),
		N64Gopher64Name:   C.GoString(&cresult.n64_gopher64_name[0]),
		XboxSignatureKey:  C.GoString(&cresult.xbox_signature_key[0]),
		HeaderTitle:       C.GoString(&cresult.header_title[0]),
		GenesisRAMType:    uint32(cresult.genesis_ram_type),
		GenesisRAMStart:   uint32(cresult.genesis_ram_start),
		GenesisRAMEnd:     uint32(cresult.genesis_ram_end),
		DiscNumber:        uint32(cresult.disc_number),
		DiscCount:         uint32(cresult.disc_count),
	}
}

// SaveShape is the archive shape a save unit travels in; see docs/save-units.md.
type SaveShape int

const (
	SaveShapeNone   SaveShape = C.SIGIL_SAVE_SHAPE_NONE
	SaveShapeSingle SaveShape = C.SIGIL_SAVE_SHAPE_SINGLE
	SaveShapeMulti  SaveShape = C.SIGIL_SAVE_SHAPE_MULTI
	SaveShapeFolder SaveShape = C.SIGIL_SAVE_SHAPE_FOLDER
)

func (s SaveShape) String() string {
	switch s {
	case SaveShapeNone:
		return "none"
	case SaveShapeSingle:
		return "single"
	case SaveShapeMulti:
		return "multi"
	case SaveShapeFolder:
		return "folder"
	default:
		return fmt.Sprintf("SaveShape(%d)", int(s))
	}
}

// SaveRole is what a member is to its unit.
type SaveRole int

const (
	SaveRolePrimary SaveRole = C.SIGIL_SAVE_ROLE_PRIMARY
	SaveRoleSidecar SaveRole = C.SIGIL_SAVE_ROLE_SIDECAR
	SaveRoleRTC     SaveRole = C.SIGIL_SAVE_ROLE_RTC
)

func (r SaveRole) String() string {
	switch r {
	case SaveRolePrimary:
		return "primary"
	case SaveRoleSidecar:
		return "sidecar"
	case SaveRoleRTC:
		return "rtc"
	default:
		return fmt.Sprintf("SaveRole(%d)", int(r))
	}
}

// SaveArea is whose a save is on an emulator that keeps saves per user profile.
type SaveArea int

const (
	SaveAreaNone    SaveArea = C.SIGIL_SAVE_AREA_NONE
	SaveAreaAccount SaveArea = C.SIGIL_SAVE_AREA_ACCOUNT
	SaveAreaDevice  SaveArea = C.SIGIL_SAVE_AREA_DEVICE
)

func (a SaveArea) String() string {
	switch a {
	case SaveAreaNone:
		return "none"
	case SaveAreaAccount:
		return "account"
	case SaveAreaDevice:
		return "device"
	default:
		return fmt.Sprintf("SaveArea(%d)", int(a))
	}
}

// SaveMember is one file of a save unit. Path is relative to the save root;
// Entry is its archive name.
type SaveMember struct {
	Path    string
	Entry   string
	Role    SaveRole
	Present bool
	Area    SaveArea
}

// Profile is a user profile the emulator lists. ID is how its save folder is
// named.
type Profile struct {
	ID   string
	Name string
}

// SaveUnit is every file under a save root that belongs to one game, and the
// hashes the RomM server computes for it.
type SaveUnit struct {
	Key          string
	Shape        SaveShape
	Members      []SaveMember
	Expected     []SaveMember
	Unkeyed      []string
	Artifact     string
	ContentHash  string
	IdentityHash string
	Alternates   []SaveAlternate // Files other option values would take.
}

// SaveAlternate is a file under the save root the layout would take with
// other option values: a save kept under another mode or by an older build
// of the core. Passing Options takes it.
type SaveAlternate struct {
	Path    string
	Shared  bool // A file every game shares, as in Unkeyed.
	Options map[string]string
}

func goAlternates(list *C.sigil_save_alternate, count C.size_t) []SaveAlternate {
	var out []SaveAlternate
	for _, a := range unsafe.Slice(list, count) {
		options := map[string]string{}
		for _, o := range a.options[:a.option_count] {
			options[C.GoString(o.key)] = C.GoString(o.value)
		}
		out = append(out, SaveAlternate{Path: C.GoString(&a.path[0]), Shared: a.shared != 0, Options: options})
	}
	return out
}

// LocateOptions are the optional inputs to LocateSaves. SaveRoot has the
// root listed; Listing (root-relative paths) comes from your own filesystem
// layer instead. Options are the core's current option values; only the
// keys the layout names are read. Profile picks the profile on a layout with
// profiles.
type LocateOptions struct {
	SaveRoot string
	Listing  []string
	Options  map[string]string
	Profile  string
}

// ContentStem is the base name RetroArch names save files after; see
// docs/save-units.md, "Stem".
func ContentStem(contentPath string) string {
	cname := C.CString(contentPath)
	defer C.free(unsafe.Pointer(cname))
	out := (*C.char)(C.calloc(C.SIGIL_SAVE_ENTRY_MAX, 1))
	defer C.free(unsafe.Pointer(out))
	C.sigil_content_stem(cname, out, C.SIGIL_SAVE_ENTRY_MAX)
	return C.GoString(out)
}

// UnitIdentity returns the identity hash collect and restore give unit, a
// unit as RomM stores it, for a game on platform (gb or gbc) whose ROM has
// the Feature* bits features.
func UnitIdentity(platform string, features uint32, unit []byte) (string, error) {
	cplatform := C.CString(platform)
	defer C.free(unsafe.Pointer(cplatform))
	cunit := C.malloc(C.size_t(len(unit) + 1))
	defer C.free(cunit)
	copy(unsafe.Slice((*byte)(cunit), len(unit)), unit)
	out := (*C.char)(C.calloc(33, 1))
	defer C.free(unsafe.Pointer(out))
	if err := errFromCode(C.sigil_unit_identity(cplatform, C.uint32_t(features), (*C.uint8_t)(cunit), C.size_t(len(unit)), out)); err != nil {
		return "", err
	}
	return C.GoString(out), nil
}

// LayoutSubdirs names the subfolders under the save root a layout writes
// into, so the caller knows what to list.
func LayoutSubdirs(layout string) []string {
	const cap = 16
	clayout := C.CString(layout)
	defer C.free(unsafe.Pointer(clayout))
	out := (**C.char)(C.calloc(cap, C.size_t(unsafe.Sizeof((*C.char)(nil)))))
	defer C.free(unsafe.Pointer(out))
	n := int(C.sigil_save_layout_subdirs(clayout, out, cap))
	subdirs := make([]string, 0, n)
	for _, s := range unsafe.Slice(out, n) {
		subdirs = append(subdirs, C.GoString(s))
	}
	return subdirs
}

// LayoutOption is a core option a layout reads. Values is empty for a
// free-form value. Default is the value an absent option counts as, "" when
// the layout's files need it set.
type LayoutOption struct {
	Key     string
	Values  []string
	Default string
}

// Layout is one layout row. ID is what Collect and Restore take as core;
// Platform is "" for a row that applies to any platform. RegionOption names
// the option that picks a shared file by the disc's region, or "". Profiles
// is true when an account save needs a user profile; NeedsExisting when
// Restore can name a new file only after one of the game's files already
// there, or the emulator's save index.
type Layout struct {
	ID            string
	Platform      string
	Options       []LayoutOption
	RegionOption  string
	Profiles      bool
	NeedsExisting bool
}

// Layouts returns the layout rows for platform (a slug, aliases accepted),
// or every row when it is "": the libretro default row first, then each row
// limited to that platform and each row that applies to any.
func Layouts(platform string) ([]Layout, error) {
	var cplatform *C.char
	if platform != "" {
		cplatform = C.CString(platform)
		defer C.free(unsafe.Pointer(cplatform))
	}
	var cinfo *C.sigil_layout_info
	var count C.size_t
	if err := errFromCode(C.sigil_layouts(cplatform, &cinfo, &count)); err != nil {
		return nil, err
	}
	defer C.sigil_layouts_free(cinfo)
	out := make([]Layout, 0, int(count))
	for _, info := range unsafe.Slice(cinfo, int(count)) {
		layout := Layout{
			ID:            C.GoString(&info.id[0]),
			Platform:      C.GoString(&info.platform[0]),
			RegionOption:  C.GoString(&info.region_option[0]),
			Profiles:      info.profiles != 0,
			NeedsExisting: info.needs_existing != 0,
		}
		for _, o := range info.options[:info.option_count] {
			option := LayoutOption{Key: C.GoString(&o.key[0]), Default: C.GoString(&o.default_value[0])}
			for _, v := range o.values[:o.value_count] {
				option.Values = append(option.Values, C.GoString(&v[0]))
			}
			layout.Options = append(layout.Options, option)
		}
		out = append(out, layout)
	}
	return out, nil
}

const pathCap = 4096

// SaveBase returns, on a layout with profiles, the emulator's base folder for
// path and the profile folder path lies in ("" for none); Collect, Restore
// and LocateSaves re-root there themselves. On other layouts it returns path
// and "".
func SaveBase(layout, path string) (base, profile string, err error) {
	clayout := C.CString(layout)
	defer C.free(unsafe.Pointer(clayout))
	cpath := C.CString(path)
	defer C.free(unsafe.Pointer(cpath))
	cbase := (*C.char)(C.calloc(pathCap, 1))
	defer C.free(unsafe.Pointer(cbase))
	cprofile := (*C.char)(C.calloc(C.SIGIL_PROFILE_ID_MAX, 1))
	defer C.free(unsafe.Pointer(cprofile))
	rc := C.sigil_save_base(clayout, cpath, cbase, pathCap, cprofile, C.SIGIL_PROFILE_ID_MAX)
	if err := errFromCode(rc); err != nil {
		return "", "", err
	}
	return C.GoString(cbase), C.GoString(cprofile), nil
}

func layoutTop(layout string) string {
	clayout := C.CString(layout)
	defer C.free(unsafe.Pointer(clayout))
	if top := C.sigil_save_layout_top(clayout); top != nil {
		return C.GoString(top)
	}
	return ""
}

// saveFolder is a folder opened as a save root by sigil_save_folder_open or
// sigil_sync_folder_open: they list it into a request that holds no listing
// and fill the callbacks that read and write it. The listing and callbacks
// stay valid until close.
type saveFolder struct {
	folder *C.sigil_save_folder
}

func openSaveFolder(root string, creq *C.sigil_save_request) (saveFolder, error) {
	croot := C.CString(root)
	defer C.free(unsafe.Pointer(croot))
	var f saveFolder
	return f, errFromCode(C.sigil_save_folder_open(croot, creq, &f.folder))
}

func openSyncFolder(root string, creq *C.sigil_sync_request) (saveFolder, error) {
	croot := C.CString(root)
	defer C.free(unsafe.Pointer(croot))
	var f saveFolder
	return f, errFromCode(C.sigil_sync_folder_open(croot, creq, &f.folder))
}

func (f saveFolder) close() {
	C.sigil_save_folder_free(f.folder)
}

// ListSaveRoot returns the root-relative paths of the files directly in root
// plus those under the layout's subfolders. On a layout with profiles whose
// base sits below root, it lists the subfolders under each such base. A
// symbolic link leading outside root is left out; sigil.h, "Save folders",
// has the rules.
func ListSaveRoot(root, layout string) ([]string, error) {
	var a cAllocs
	defer a.free()
	creq := (*C.sigil_save_request)(a.alloc(C.sizeof_sigil_save_request))
	creq.struct_version = C.SIGIL_SAVE_REQUEST_V1
	creq.layout = a.str(layout)
	folder, err := openSaveFolder(root, creq)
	if err != nil {
		return nil, err
	}
	defer folder.close()
	var out []string
	for _, p := range unsafe.Slice(creq.listing, int(creq.listing_count)) {
		out = append(out, C.GoString(p))
	}
	return out, nil
}

// ListProfiles returns the profiles the emulator lists around saveRoot, for
// asking the user which one they play as when Collect or Restore returned
// ErrAmbiguous. ErrUnsupportedFormat for a core whose saves aren't kept per
// profile.
func ListProfiles(core, saveRoot string) ([]Profile, error) {
	root, _, err := rooted(core, saveRoot, "")
	if err != nil {
		return nil, err
	}
	var a cAllocs
	defer a.free()
	creq := (*C.sigil_save_request)(a.alloc(C.sizeof_sigil_save_request))
	creq.struct_version = C.SIGIL_SAVE_REQUEST_V1
	creq.layout = a.str(core)
	folder, err := openSaveFolder(root, creq)
	if err != nil {
		return nil, err
	}
	defer folder.close()
	var cprofiles *C.sigil_save_profile
	var count C.size_t
	if err := errFromCode(C.sigil_save_profiles(creq, &cprofiles, &count)); err != nil {
		return nil, err
	}
	defer C.sigil_save_profiles_free(cprofiles)
	var out []Profile
	for _, p := range unsafe.Slice(cprofiles, int(count)) {
		out = append(out, Profile{ID: C.GoString(&p.id[0]), Name: C.GoString(&p.name[0])})
	}
	return out, nil
}

// rooted returns the folder to list and write under for saveRoot, and the
// profile: one given wins over the one saveRoot lies in.
func rooted(core, saveRoot, profile string) (string, string, error) {
	base, implied, err := SaveBase(core, saveRoot)
	if err != nil {
		return "", "", err
	}
	if profile == "" {
		profile = implied
	}
	return base, profile, nil
}

// cAllocs tracks C memory a call hands to sigil, freed together afterwards.
type cAllocs struct {
	ptrs []unsafe.Pointer
}

func (a *cAllocs) alloc(size C.size_t) unsafe.Pointer {
	p := C.calloc(1, size)
	a.ptrs = append(a.ptrs, p)
	return p
}

func (a *cAllocs) str(s string) *C.char {
	p := C.CString(s)
	a.ptrs = append(a.ptrs, unsafe.Pointer(p))
	return p
}

func (a *cAllocs) strings(items []string) **C.char {
	arr := (**C.char)(a.alloc(C.size_t(len(items)+1) * C.size_t(unsafe.Sizeof((*C.char)(nil)))))
	for i, s := range items {
		unsafe.Slice(arr, len(items))[i] = a.str(s)
	}
	return arr
}

func (a *cAllocs) free() {
	for _, p := range a.ptrs {
		C.free(p)
	}
	a.ptrs = nil
}

// fillSaveRequest fills creq for game running under core; every buffer it
// points at is owned by a. A nil listing leaves the listing to the save
// folder that opens root.
func fillSaveRequest(a *cAllocs, creq *C.sigil_save_request, game *Result, core, contentPath string,
	listing []string, options map[string]string, root, profile string) {
	if root != "" {
		creq.root_path = a.str(root)
	}
	if profile != "" {
		creq.profile = a.str(profile)
	}
	cresult := (*C.sigil_result)(a.alloc(C.sizeof_sigil_result))
	cresult.struct_version = C.SIGIL_RESULT_V7
	cresult.features = C.uint32_t(game.Features)
	cresult.platform = C.sigil_platform(game.Platform)
	copyChars(cresult.title_id[:], game.TitleID)
	copyChars(cresult.raw_serial[:], game.RawSerial)
	copyChars(cresult.save_id[:], game.SaveID)
	copyChars(cresult.n64_header[:], game.N64Header)
	copyChars(cresult.n64_md5[:], game.N64MD5)
	copyChars(cresult.n64_md5_n64[:], game.N64MD5N64)
	copyChars(cresult.n64_sha256[:], game.N64SHA256)
	copyChars(cresult.n64_gopher64_name[:], game.N64Gopher64Name)
	copyChars(cresult.xbox_signature_key[:], game.XboxSignatureKey)
	copyChars(cresult.header_title[:], game.HeaderTitle)
	cresult.genesis_ram_type = C.uint32_t(game.GenesisRAMType)
	cresult.genesis_ram_start = C.uint32_t(game.GenesisRAMStart)
	cresult.genesis_ram_end = C.uint32_t(game.GenesisRAMEnd)

	creq.struct_version = C.SIGIL_SAVE_REQUEST_V1
	creq.layout = a.str(core)
	if game.PlatformSlug != "" {
		creq.platform = a.str(game.PlatformSlug)
	}
	creq.content_path = a.str(contentPath)
	creq.result = cresult
	creq.features = C.uint32_t(game.Features)
	if game.N64GoodName != "" {
		creq.n64_goodname = a.str(game.N64GoodName)
	}

	keys := make([]string, 0, len(options))
	for k := range options {
		keys = append(keys, k)
	}
	sort.Strings(keys)
	coptions := (*C.sigil_save_option)(a.alloc(C.size_t(len(keys)+1) * C.sizeof_sigil_save_option))
	copts := unsafe.Slice(coptions, len(keys))
	for i, key := range keys {
		copts[i].key = a.str(key)
		copts[i].value = a.str(options[key])
	}
	creq.options = coptions
	creq.option_count = C.size_t(len(keys))
	if listing != nil {
		creq.listing = a.strings(listing)
		creq.listing_count = C.size_t(len(listing))
	}
}

// LocateSaves returns the files under a save root that belong to game when
// core runs contentPath. No save is read; on a layout with profiles the
// emulator's profile list is, when opts.SaveRoot is given, and the hashes are
// filled. opts may be nil. docs/quickstart-guides/go.md defines every input.
func LocateSaves(game *Result, core, contentPath string, opts *LocateOptions) (*SaveUnit, error) {
	if game == nil {
		return nil, ErrInvalidArg
	}
	if opts == nil {
		opts = &LocateOptions{}
	}
	root, profile := "", opts.Profile
	if opts.SaveRoot != "" {
		var err error
		if root, profile, err = rooted(core, opts.SaveRoot, profile); err != nil {
			return nil, err
		}
	}
	listing := opts.Listing
	if listing == nil && root == "" {
		listing = []string{}
	}

	var a cAllocs
	defer a.free()
	creq := (*C.sigil_save_request)(a.alloc(C.sizeof_sigil_save_request))
	fillSaveRequest(&a, creq, game, core, contentPath, listing, opts.Options, root, profile)
	if root != "" {
		folder, err := openSaveFolder(root, creq)
		if err != nil {
			return nil, err
		}
		defer folder.close()
		if layoutTop(core) == "" {
			creq.open = nil
		}
	}

	var cunit *C.sigil_save_unit
	rc := C.sigil_save_resolve(creq, &cunit)
	if err := errFromCode(rc); err != nil {
		return nil, err
	}
	defer C.sigil_save_unit_free(cunit)

	unit := &SaveUnit{
		Key:          C.GoString(&cunit.key[0]),
		Shape:        SaveShape(cunit.shape),
		Members:      goMembers(cunit.members, int(cunit.member_count)),
		Expected:     goMembers(cunit.expected, int(cunit.expected_count)),
		Artifact:     C.GoString(&cunit.artifact[0]),
		ContentHash:  C.GoString(&cunit.content_hash[0]),
		IdentityHash: C.GoString(&cunit.identity_hash[0]),
		Alternates:   goAlternates(cunit.alternates, cunit.alternate_count),
	}
	for i := 0; i < int(cunit.unkeyed_count); i++ {
		item := (*[C.SIGIL_SAVE_PATH_MAX]C.char)(unsafe.Add(unsafe.Pointer(cunit.unkeyed), uintptr(i)*C.SIGIL_SAVE_PATH_MAX))
		unit.Unkeyed = append(unit.Unkeyed, C.GoString(&item[0]))
	}
	return unit, nil
}

// HashSaves fills unit.ContentHash and unit.IdentityHash from the files
// under saveRoot.
func HashSaves(unit *SaveUnit, saveRoot string) error {
	if unit == nil || saveRoot == "" {
		return ErrInvalidArg
	}
	if len(unit.Members) == 0 {
		return nil
	}

	cmembers := (*C.sigil_save_member)(C.calloc(C.size_t(len(unit.Members)), C.sizeof_sigil_save_member))
	defer C.free(unsafe.Pointer(cmembers))
	members := unsafe.Slice(cmembers, len(unit.Members))
	for i := range unit.Members {
		copyChars(members[i].path[:], unit.Members[i].Path)
		copyChars(members[i].entry[:], unit.Members[i].Entry)
		members[i].role = C.int(unit.Members[i].Role)
		members[i].present = 1
	}

	cunit := (*C.sigil_save_unit)(C.calloc(1, C.sizeof_sigil_save_unit))
	defer C.free(unsafe.Pointer(cunit))
	cunit.struct_version = C.SIGIL_SAVE_UNIT_V1
	cunit.shape = C.int(unit.Shape)
	copyChars(cunit.key[:], unit.Key)
	cunit.members = cmembers
	cunit.member_count = C.size_t(len(unit.Members))

	var a cAllocs
	defer a.free()
	creq := (*C.sigil_save_request)(a.alloc(C.sizeof_sigil_save_request))
	creq.struct_version = C.SIGIL_SAVE_REQUEST_V1
	creq.listing = a.strings(nil)
	folder, err := openSaveFolder(saveRoot, creq)
	if err != nil {
		return err
	}
	defer folder.close()
	if err := errFromCode(C.sigil_save_hash(cunit, creq.open, creq.open_ctx)); err != nil {
		return err
	}
	unit.ContentHash = C.GoString(&cunit.content_hash[0])
	unit.IdentityHash = C.GoString(&cunit.identity_hash[0])
	return nil
}

func copyChars(dst []C.char, s string) {
	n := len(s)
	if n > len(dst)-1 {
		n = len(dst) - 1
	}
	for i := 0; i < n; i++ {
		dst[i] = C.char(s[i])
	}
	dst[n] = 0
}

func goMembers(members *C.sigil_save_member, count int) []SaveMember {
	if count == 0 {
		return nil
	}
	out := make([]SaveMember, 0, count)
	for _, m := range unsafe.Slice(members, count) {
		out = append(out, SaveMember{
			Path:    C.GoString(&m.path[0]),
			Entry:   C.GoString(&m.entry[0]),
			Role:    SaveRole(m.role),
			Present: m.present != 0,
			Area:    SaveArea(m.area),
		})
	}
	return out
}

// CardFormat is the file format a memory card was read from.
type CardFormat int

const (
	CardFormatUnknown      CardFormat = C.SIGIL_CARD_FORMAT_UNKNOWN
	CardFormatPS1Raw       CardFormat = C.SIGIL_CARD_FORMAT_PS1_RAW
	CardFormatPS1GME       CardFormat = C.SIGIL_CARD_FORMAT_PS1_GME
	CardFormatPS1VMP       CardFormat = C.SIGIL_CARD_FORMAT_PS1_VMP
	CardFormatPS2          CardFormat = C.SIGIL_CARD_FORMAT_PS2
	CardFormatGameCubeRaw  CardFormat = C.SIGIL_CARD_FORMAT_GAMECUBE_RAW
	CardFormatDreamcastVMU CardFormat = C.SIGIL_CARD_FORMAT_DREAMCAST_VMU
	CardFormatSaturnBackup CardFormat = C.SIGIL_CARD_FORMAT_SATURN_BACKUP
	CardFormatSegaCDBRAM   CardFormat = C.SIGIL_CARD_FORMAT_SEGACD_BRAM
)

func (f CardFormat) String() string {
	switch f {
	case CardFormatPS1Raw:
		return "ps1-raw"
	case CardFormatPS1GME:
		return "ps1-gme"
	case CardFormatPS1VMP:
		return "ps1-vmp"
	case CardFormatPS2:
		return "ps2"
	case CardFormatGameCubeRaw:
		return "gamecube-raw"
	case CardFormatDreamcastVMU:
		return "dreamcast-vmu"
	case CardFormatSaturnBackup:
		return "saturn-backup"
	case CardFormatSegaCDBRAM:
		return "segacd-bram"
	default:
		return "unknown"
	}
}

// CardEntry is one save on a memory card. OwnerID is the product code it
// carries, or "" when it has none.
type CardEntry struct {
	Name       string
	OwnerID    string
	Blocks     uint32
	FirstBlock uint32
}

// CardListing is the saves on a memory card and the space left on it.
// CorruptEntries are the saves left out as corrupt that the card still names,
// with Blocks 0.
type CardListing struct {
	Format         CardFormat
	TotalBlocks    uint32
	FreeBlocks     uint32
	FreeSlots      uint32
	CorruptCount   uint32
	Entries        []CardEntry
	CorruptEntries []CardEntry
}

func cardEntries(entries *C.sigil_card_entry, count C.size_t) []CardEntry {
	var out []CardEntry
	for _, e := range unsafe.Slice(entries, int(count)) {
		out = append(out, CardEntry{
			Name:       C.GoString(&e.name[0]),
			OwnerID:    C.GoString(&e.owner_id[0]),
			Blocks:     uint32(e.blocks),
			FirstBlock: uint32(e.first_block),
		})
	}
	return out
}

// ListCard returns the saves on the memory card at path. The card format is
// detected from its content.
func ListCard(path string) (*CardListing, error) {
	cpath := C.CString(path)
	defer C.free(unsafe.Pointer(cpath))
	io := C.sigil_io_open_file(cpath)
	if io == nil {
		return nil, ErrIO
	}
	defer C.sigil_io_close(io)

	var clisting *C.sigil_card_listing
	if err := errFromCode(C.sigil_card_list(io, &clisting)); err != nil {
		return nil, err
	}
	defer C.sigil_card_listing_free(clisting)

	return &CardListing{
		Format:         CardFormat(clisting.format),
		TotalBlocks:    uint32(clisting.total_blocks),
		FreeBlocks:     uint32(clisting.free_blocks),
		FreeSlots:      uint32(clisting.free_slots),
		CorruptCount:   uint32(clisting.corrupt_count),
		Entries:        cardEntries(clisting.entries, clisting.entry_count),
		CorruptEntries: cardEntries(clisting.corrupt_entries, clisting.corrupt_entry_count),
	}, nil
}

// CardDamage is what is wrong with a damaged save or card structure.
type CardDamage int

const (
	CardDamageChain            CardDamage = C.SIGIL_CARD_DAMAGE_CHAIN
	CardDamageChainUnwritten   CardDamage = C.SIGIL_CARD_DAMAGE_CHAIN_UNWRITTEN
	CardDamageChainBroken      CardDamage = C.SIGIL_CARD_DAMAGE_CHAIN_BROKEN
	CardDamageSizeMismatch     CardDamage = C.SIGIL_CARD_DAMAGE_SIZE_MISMATCH
	CardDamageBlocksShared     CardDamage = C.SIGIL_CARD_DAMAGE_BLOCKS_SHARED
	CardDamageBlocksInUse      CardDamage = C.SIGIL_CARD_DAMAGE_BLOCKS_IN_USE
	CardDamageChecksumMismatch CardDamage = C.SIGIL_CARD_DAMAGE_CHECKSUM_MISMATCH
	CardDamageUnverifiable     CardDamage = C.SIGIL_CARD_DAMAGE_UNVERIFIABLE
	CardDamageCopyDamaged      CardDamage = C.SIGIL_CARD_DAMAGE_COPY_DAMAGED
)

func (d CardDamage) String() string {
	switch d {
	case CardDamageChainUnwritten:
		return "chain-unwritten"
	case CardDamageChainBroken:
		return "chain-broken"
	case CardDamageSizeMismatch:
		return "size-mismatch"
	case CardDamageBlocksShared:
		return "blocks-shared"
	case CardDamageBlocksInUse:
		return "blocks-in-use"
	case CardDamageChecksumMismatch:
		return "checksum-mismatch"
	case CardDamageUnverifiable:
		return "unverifiable"
	case CardDamageCopyDamaged:
		return "copy-damaged"
	default:
		return "chain"
	}
}

// CardRepairEntry is one damaged item on a card. Name is the save as
// CorruptEntries names it, "" for the card's own structures. Repaired says
// whether CardRepair.Data holds the fix.
type CardRepairEntry struct {
	Name       string
	OwnerID    string
	FirstBlock uint32
	Damage     CardDamage
	Repaired   bool
}

// CardRepair is what RepairCard found. Data is the whole card with every
// repair applied, in the form it was read, or nil when nothing was repaired.
type CardRepair struct {
	Format  CardFormat
	Data    []byte
	Entries []CardRepairEntry
}

// RepairCard repairs what the memory card at path proves about itself and
// reports the rest as unrecoverable, for a card Collect refused with
// ErrDamaged. It writes nothing: write Data back if you choose, keeping the
// original, then collect again.
func RepairCard(path string) (*CardRepair, error) {
	cpath := C.CString(path)
	defer C.free(unsafe.Pointer(cpath))
	io := C.sigil_io_open_file(cpath)
	if io == nil {
		return nil, ErrIO
	}
	defer C.sigil_io_close(io)

	var creport *C.sigil_card_repair_report
	if err := errFromCode(C.sigil_card_repair(io, &creport)); err != nil {
		return nil, err
	}
	defer C.sigil_card_repair_report_free(creport)

	out := &CardRepair{Format: CardFormat(creport.format)}
	if creport.data != nil {
		out.Data = C.GoBytes(unsafe.Pointer(creport.data), C.int(creport.len))
	}
	for _, e := range unsafe.Slice(creport.entries, int(creport.entry_count)) {
		out.Entries = append(out.Entries, CardRepairEntry{
			Name:       C.GoString(&e.name[0]),
			OwnerID:    C.GoString(&e.owner_id[0]),
			FirstBlock: uint32(e.first_block),
			Damage:     CardDamage(e.damage),
			Repaired:   e.repaired != 0,
		})
	}
	return out, nil
}

// SyncOptions are the optional inputs to Collect and Restore. Listing
// (root-relative paths) replaces listing the save root; GameIDs are every id
// the game's saves may carry (all discs of a set); State is what the last call
// returned for this game.
type SyncOptions struct {
	Listing        []string
	Options        map[string]string
	GameIDs        []string
	State          []byte
	OverwriteLocal bool
	// Saturn, Sega CD, Dreamcast: names from Unowned, or ErrExists's Problem,
	// the user said belong to this game. Xbox: files from ErrCrypto's Problem
	// the user said to copy as they are.
	Claimed    []string
	Companions []Companion // Collect: games whose saves this game reads, carried in its unit on a card.
	Repair     bool        // Rebuild what ErrDamaged named, where sigil can.
	Profile    string      // Layouts with profiles: the profile whose saves to take, by Profile.ID.
	// Restore: write only the parts that change of a file every game's saves
	// sit in (an Xbox drive image), in place, instead of the whole file
	// through a temporary file renamed over it. docs/sync.md, "Writing and
	// removing", says what a restore stopped part way leaves.
	WritesParts bool
	// Restore: the file name the unit was stored under, as RomM reports it
	// (its file_name). The name is a hint: it places a save (a lone N64 pak,
	// a Saturn, Sega CD or Dreamcast volume off the main device) or picks
	// N64 SRAM's and flash's byte order, and never decides what kind of save
	// the unit holds. "" places a lone pak in pak 1 and a raw volume on the
	// main device.
	UnitName string
}

// Companion is a game whose saves this game reads, as a sequel reads its
// prequel's. On a card platform Collect carries its saves in the game's unit;
// on a volume platform the save-name table tells its saves on a shared volume
// from unclaimed ones.
type Companion struct {
	GameIDs []string
}

// OtherID is an id on the game's own card that is neither the game's nor a
// companion's, with the count of saves that carry it.
type OtherID struct {
	ID    string
	Saves int
}

// ProblemError is an error of Collect or Restore that names what is at fault:
// the save that didn't fit (ErrNoSpace, with BlocksShort the blocks it lacked,
// 0 when the free blocks were there but a directory slot or a Dreamcast game
// file's starting blocks weren't), the carried save from another region
// (ErrRegion), the volume that changed since the last collect or restore
// (ErrUncollected), the damaged file (ErrDamaged), the unit member with no file to
// go in (ErrNoTarget), the files that could each be the emulator's card or the
// profiles that could each take the saves, one per line (ErrAmbiguous), the
// save Dolphin's GCI folder has no free name for or the saves on a shared volume
// in the way of a unit save of the same name, one per line (ErrExists), the file a
// Restore's write, read-back, rename or removal failed on (ErrIO), the Xbox
// files whose signature sigil can't make again, one per line (ErrCrypto), what
// holds the key an Xbox save has to be signed again with (ErrNeedsKey:
// xbox_signature_key, the result's field, eeprom_path, the option, or
// eeprom.bin, the file), or the key of an option the emulator has no default
// for that SyncOptions.Options lacks or gives empty (ErrInvalidArg; any other
// bad call is a bare ErrInvalidArg).
// Profiles lists every profile the emulator lists: when you don't know which
// one the user plays as, ask them from it (or ListProfiles) and pass
// SyncOptions.Profile. With ErrIO, State is the state to store, as after a
// Restore that succeeded. It matches its error with errors.Is.
type ProblemError struct {
	Err         error
	Problem     string
	BlocksShort uint32
	Profiles    []Profile
	State       []byte
}

func (e *ProblemError) Error() string {
	if e.BlocksShort > 0 {
		return fmt.Sprintf("%v: %s (%d blocks short)", e.Err, e.Problem, e.BlocksShort)
	}
	return fmt.Sprintf("%v: %s", e.Err, e.Problem)
}

func (e *ProblemError) Unwrap() error { return e.Err }

// SyncResult is what Collect or Restore produced. Store State and pass it to
// the next call for this game. Restore describes the unit as received: its
// ContentHash and Shape, with Artifact empty.
type SyncResult struct {
	Artifact     string
	Shape        SaveShape
	Data         []byte
	ContentHash  string
	IdentityHash string
	Changed      bool
	State        []byte
	Unowned      []string        // Saturn, Sega CD, Dreamcast: the saves on a shared volume no owner rule gives a game.
	RestoreAgain bool            // The saves the last Restore wrote were overwritten, or it stopped with some files written.
	OtherIDs     []OtherID       // Collect, card platforms: ids on the game's own card no companion carries.
	Profiles     []Profile       // Layouts with profiles: every profile the emulator lists.
	Profile      string          // The profile whose saves were taken or written.
	Alternates   []SaveAlternate // Files other option values would take.
	// Restore: the unit ended in the hardcore marker Argosy appended to
	// uploads before it used sigil. Restore left it out of the saves.
	HardcoreMarker bool
	// Collect: the first UnownedChanged names in Unowned are new or
	// rewritten since the last collect saw their volume.
	UnownedChanged int
	// Layouts with profiles: the profile the account saves' own records
	// name as the one they were made under, as Xenia keeps it in a save's
	// header. Collect reads the saves, Restore the unit. "" when the records
	// name none, or name different ones.
	MakerProfile string
	// Collect: the unit's length in bytes, Data's or the file CollectTo
	// wrote; for a CollectTo that hashes only, its length with every file
	// stored uncompressed. 0 when the game has no saves.
	UnitSize uint64
}

// syncCall runs one collect or restore on a filled request.
type syncCall func(a *cAllocs, creq *C.sigil_sync_request, cres **C.sigil_sync_result) C.int

func goProfiles(cres *C.sigil_sync_result) []Profile {
	var out []Profile
	for _, p := range unsafe.Slice(cres.profiles, cres.profile_count) {
		out = append(out, Profile{ID: C.GoString(&p.id[0]), Name: C.GoString(&p.name[0])})
	}
	return out
}

func runSync(call syncCall, game *Result, core, contentPath, saveRoot string, opts *SyncOptions) (*SyncResult, error) {
	if game == nil || saveRoot == "" {
		return nil, ErrInvalidArg
	}
	if opts == nil {
		opts = &SyncOptions{}
	}
	root, profile, err := rooted(core, saveRoot, opts.Profile)
	if err != nil {
		return nil, err
	}

	var a cAllocs
	defer a.free()
	creq := (*C.sigil_sync_request)(a.alloc(C.sizeof_sigil_sync_request))
	creq.struct_version = C.SIGIL_SYNC_REQUEST_V5
	fillSaveRequest(&a, &creq.save, game, core, contentPath, opts.Listing, opts.Options, root, profile)
	if opts.UnitName != "" {
		creq.unit_name = a.str(opts.UnitName)
	}
	creq.game_ids = a.strings(opts.GameIDs)
	creq.game_id_count = C.size_t(len(opts.GameIDs))
	creq.claimed = a.strings(opts.Claimed)
	creq.claimed_count = C.size_t(len(opts.Claimed))
	if n := len(opts.Companions); n > 0 {
		companions := (*C.sigil_sync_companion)(a.alloc(C.size_t(n) * C.sizeof_sigil_sync_companion))
		slots := unsafe.Slice(companions, n)
		for i := range slots {
			k := &slots[i]
			k.game_ids = a.strings(opts.Companions[i].GameIDs)
			k.game_id_count = C.size_t(len(opts.Companions[i].GameIDs))
		}
		creq.companions = companions
		creq.companion_count = C.size_t(n)
	}
	if opts.OverwriteLocal {
		creq.overwrite_local = 1
	}
	if opts.Repair {
		creq.repair = 1
	}
	if len(opts.State) > 0 {
		state := a.alloc(C.size_t(len(opts.State)))
		copy(unsafe.Slice((*byte)(state), len(opts.State)), opts.State)
		creq.state = (*C.uint8_t)(state)
		creq.state_len = C.size_t(len(opts.State))
	}
	folder, err := openSyncFolder(root, creq)
	if err != nil {
		return nil, err
	}
	defer folder.close()
	if !opts.WritesParts {
		creq.write_at = nil
	}

	var cres *C.sigil_sync_result
	rc := call(&a, creq, &cres)
	if cres != nil {
		defer C.sigil_sync_result_free(cres)
	}
	if err := errFromCode(rc); err != nil {
		if cres != nil && cres.problem[0] != 0 {
			pe := &ProblemError{Err: err, Problem: C.GoString(&cres.problem[0]),
				BlocksShort: uint32(cres.blocks_short), Profiles: goProfiles(cres)}
			if cres.state != nil {
				pe.State = C.GoBytes(unsafe.Pointer(cres.state), C.int(cres.state_len))
			}
			return nil, pe
		}
		return nil, err
	}
	out := &SyncResult{
		Artifact:       C.GoString(&cres.artifact[0]),
		Shape:          SaveShape(cres.shape),
		ContentHash:    C.GoString(&cres.content_hash[0]),
		IdentityHash:   C.GoString(&cres.identity_hash[0]),
		Changed:        cres.changed != 0,
		RestoreAgain:   cres.restore_again != 0,
		Profiles:       goProfiles(cres),
		Profile:        C.GoString(&cres.profile[0]),
		Alternates:     goAlternates(cres.alternates, cres.alternate_count),
		HardcoreMarker: cres.hardcore_marker != 0,
		UnownedChanged: int(cres.unowned_changed),
		MakerProfile:   C.GoString(&cres.maker_profile[0]),
		UnitSize:       uint64(cres.unit_size),
	}
	if cres.data != nil {
		out.Data = C.GoBytes(unsafe.Pointer(cres.data), C.int(cres.len))
	}
	if cres.state != nil {
		out.State = C.GoBytes(unsafe.Pointer(cres.state), C.int(cres.state_len))
	}
	for _, name := range unsafe.Slice(cres.unowned, cres.unowned_count) {
		out.Unowned = append(out.Unowned, C.GoString(&name[0]))
	}
	for _, o := range unsafe.Slice(cres.other_ids, cres.other_id_count) {
		out.OtherIDs = append(out.OtherIDs, OtherID{ID: C.GoString(&o.id[0]), Saves: int(o.saves)})
	}
	return out, nil
}

// Collect gathers game's saves under saveRoot into the unit that travels to
// RomM, each companion's saves on a card carried beside them. Store the
// returned State once the unit reached RomM. docs/quickstart-guides/go.md
// defines every input.
func Collect(game *Result, core, contentPath, saveRoot string, opts *SyncOptions) (*SyncResult, error) {
	return runSync(func(_ *cAllocs, creq *C.sigil_sync_request, cres **C.sigil_sync_result) C.int {
		return C.sigil_collect(creq, cres)
	}, game, core, contentPath, saveRoot, opts)
}

//export sigilGoUnitFileWriteAt
func sigilGoUnitFileWriteAt(ctx unsafe.Pointer, offset C.uint64_t, data unsafe.Pointer, n C.size_t) C.int {
	file := cgo.Handle(*(*C.uintptr_t)(ctx)).Value().(*os.File)
	if _, err := file.WriteAt(unsafe.Slice((*byte)(data), int(n)), int64(offset)); err != nil {
		return -1
	}
	return 0
}

// CollectTo is Collect with the unit written to the file into instead of
// returned: the file is created or emptied, and holds the unit, synced to
// storage, once CollectTo returns; on an error into is removed. An empty into
// reads and hashes the saves and writes nothing. The result's Data is nil
// either way, and UnitSize is the unit's length. On a layout with profiles no
// save file and no unit is held whole in memory. Errors are Collect's, ErrIO
// when into won't open or a write to it fails, and ErrUnsupportedFormat for a
// unit that would reach 4 GiB or hold more than 65535 files.
func CollectTo(into string, game *Result, core, contentPath, saveRoot string, opts *SyncOptions) (*SyncResult, error) {
	if into == "" {
		return runSync(func(_ *cAllocs, creq *C.sigil_sync_request, cres **C.sigil_sync_result) C.int {
			return C.sigil_collect_to(creq, nil, cres)
		}, game, core, contentPath, saveRoot, opts)
	}
	file, err := os.OpenFile(into, os.O_WRONLY|os.O_CREATE|os.O_TRUNC, 0o666)
	if err != nil {
		return nil, ErrIO
	}
	handle := cgo.NewHandle(file)
	defer handle.Delete()
	out, err := runSync(func(a *cAllocs, creq *C.sigil_sync_request, cres **C.sigil_sync_result) C.int {
		ctx := (*C.uintptr_t)(a.alloc(C.sizeof_uintptr_t))
		*ctx = C.uintptr_t(handle)
		sink := (*C.sigil_unit_sink)(a.alloc(C.sizeof_sigil_unit_sink))
		sink.struct_version = C.SIGIL_UNIT_SINK_V1
		sink.write_at = (*[0]byte)(C.sigilGoUnitFileWriteAt)
		sink.ctx = unsafe.Pointer(ctx)
		return C.sigil_collect_to(creq, sink, cres)
	}, game, core, contentPath, saveRoot, opts)
	if err == nil && file.Sync() != nil {
		err = ErrIO
	}
	if closeErr := file.Close(); err == nil && closeErr != nil {
		err = ErrIO
	}
	if err != nil {
		os.Remove(into)
		return nil, err
	}
	return out, nil
}

// Restore puts unit back under saveRoot and reads it back. On a card platform
// a save in the unit carrying another game's id is carried: written only where
// no save of that id is there, and left out of the conflict check, whatever
// opts.Companions lists. Each of these writes nothing: ErrConflict when the
// saves there changed since the last sync and opts.OverwriteLocal is false;
// and, as a *ProblemError naming what is at fault, ErrUncollected when a shared
// volume changed since the last collect or restore saw it (one with no record in
// opts.State is taken as it stands), ErrExists when a save on a shared volume that
// isn't the game's has a unit save's name (pass it in opts.Claimed once the user
// says it is the game's), ErrNoSpace, ErrRegion,
// ErrNoTarget, ErrAmbiguous, ErrDamaged unless
// opts.Repair rebuilt it (a card sigil can't read stays ErrDamaged), and
// ErrInvalidArg naming an option the emulator needs that opts lacks, which
// Collect returns the same way. Files are written to temporary files beside
// them and read back, then renamed over them once every one is written, so a
// failed write changes none of them; a rename that fails is a *ProblemError
// with ErrIO naming the file, whose State to store has the next Collect set
// RestoreAgain.
func Restore(unit []byte, game *Result, core, contentPath, saveRoot string, opts *SyncOptions) (*SyncResult, error) {
	if unit == nil {
		return nil, ErrInvalidArg
	}
	return runSync(func(a *cAllocs, creq *C.sigil_sync_request, cres **C.sigil_sync_result) C.int {
		cunit := a.alloc(C.size_t(len(unit) + 1))
		copy(unsafe.Slice((*byte)(cunit), len(unit)), unit)
		return C.sigil_restore(creq, (*C.uint8_t)(cunit), C.size_t(len(unit)), cres)
	}, game, core, contentPath, saveRoot, opts)
}

// RestoreFrom is Restore with the unit read from the file unitFile instead of
// memory. On a layout with profiles each member is read from the file in
// pieces, so no member and no unit is held whole; other units are read whole,
// as Restore reads them. Errors are Restore's, and ErrIO when unitFile won't
// open or read.
func RestoreFrom(unitFile string, game *Result, core, contentPath, saveRoot string, opts *SyncOptions) (*SyncResult, error) {
	cpath := C.CString(unitFile)
	defer C.free(unsafe.Pointer(cpath))
	io := C.sigil_io_open_file(cpath)
	if io == nil {
		return nil, ErrIO
	}
	defer C.sigil_io_close(io)
	return runSync(func(_ *cAllocs, creq *C.sigil_sync_request, cres **C.sigil_sync_result) C.int {
		return C.sigil_restore_from(creq, io, cres)
	}, game, core, contentPath, saveRoot, opts)
}

// Version returns the sigil C library version.
func Version() string { return C.GoString(C.sigil_version()) }
