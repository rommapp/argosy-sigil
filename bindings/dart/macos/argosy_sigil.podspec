# SPDX-License-Identifier: MPL-2.0
#
# CocoaPods compiles only files inside the pod, and sigil's sources sit in the
# repository around it, so a script phase builds sigil's static libraries
# with CMake (on the PATH, or from Homebrew) before the framework links them.
# The framework exports sigil's C API, which the Dart code opens.
require 'yaml'
pubspec = YAML.load_file(File.join(__dir__, '..', 'pubspec.yaml'))

Pod::Spec.new do |s|
  s.name             = 'argosy_sigil'
  s.version          = pubspec['version']
  s.summary          = 'Identifies games from their ROMs and moves their saves for RomM clients.'
  s.homepage         = 'https://github.com/rommapp/argosy-sigil'
  s.license          = { :type => 'MPL-2.0', :file => '../../../LICENSE' }
  s.author           = { 'argosy-sigil' => 'https://github.com/rommapp/argosy-sigil' }
  s.source           = { :path => '.' }
  s.source_files     = 'Classes/**/*'
  s.dependency 'FlutterMacOS'
  s.platform = :osx, '10.15'

  s.script_phase = {
    :name => 'Build sigil',
    :execution_position => :before_compile,
    :always_out_of_date => '1',
    :output_files => %w[libsigil libsigil_chdr libsigil_zstd libsigil_zlib libsigil_lzma libsigil_aes]
      .map { |name| "$(TARGET_TEMP_DIR)/sigil/#{name}.a" },
    :script => <<~SCRIPT
      set -e
      export PATH="$PATH:/opt/homebrew/bin:/usr/local/bin"
      root="$(cd -P "$PODS_TARGET_SRCROOT" && cd -P ../../.. && pwd)"
      build="$TARGET_TEMP_DIR/sigil"
      cmake -S "$root" -B "$build" -DCMAKE_BUILD_TYPE=Release \
        -DSIGIL_BUILD_CLI=OFF -DSIGIL_BUILD_TESTS=OFF -DSIGIL_BUILD_SHARED=OFF \
        "-DCMAKE_OSX_ARCHITECTURES=$(echo $ARCHS | tr ' ' ';')" \
        -DCMAKE_OSX_DEPLOYMENT_TARGET="$MACOSX_DEPLOYMENT_TARGET"
      cmake --build "$build" --target sigil
    SCRIPT
  }
  s.pod_target_xcconfig = {
    'DEFINES_MODULE' => 'YES',
    'OTHER_LDFLAGS' => '-force_load "$(TARGET_TEMP_DIR)/sigil/libsigil.a" -L"$(TARGET_TEMP_DIR)/sigil" ' \
                       '-lsigil_chdr -lsigil_zstd -lsigil_zlib -lsigil_lzma -lsigil_aes',
  }
end
