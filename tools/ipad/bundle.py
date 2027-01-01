#!/usr/bin/env python3
"""Package OpenWarcraft3 for iPad, using only SDK tools (no Xcode project)."""
import argparse
import json
from pathlib import Path
import plistlib
import shutil
import subprocess

FRAMEWORKS = ('shared', 'jass', 'sheet', 'renderer', 'game', 'menu')


def framework_plist(name, bundle_id, minimum, version='1.0'):
    return {
        'CFBundleIdentifier': bundle_id + '.' + name,
        'CFBundleExecutable': name,
        'CFBundleName': name,
        'CFBundleDisplayName': name,
        'CFBundleDevelopmentRegion': 'en',
        'CFBundleInfoDictionaryVersion': '6.0',
        'CFBundlePackageType': 'FMWK',
        'CFBundleShortVersionString': version,
        'CFBundleVersion': version if version != '1.0' else '1',
        'MinimumOSVersion': minimum,
    }


def bundle_eos(root, target, eos_framework=None, eos_config=None, eos_notice=None):
    """Embed EOSSDK.framework, player config and Epic notices when EOS is enabled,
    and ensure SDK-free bundles never carry stale credentials or EOS runtimes."""
    config_dest = target / 'share/warcraft-3/eos.cfg'
    fw_dest = target / 'Frameworks/EOSSDK.framework'
    if eos_framework is None:
        if config_dest.exists() or fw_dest.exists():
            raise SystemExit('SDK-free iPad bundle cannot carry eos.cfg or EOSSDK.framework')
        return
    binary = eos_framework / 'EOSSDK'
    plist = eos_framework / 'Info.plist'
    eula = root / 'EULA.txt'
    if not binary.is_file() or not plist.is_file():
        raise SystemExit('Missing EOSSDK.framework binary or Info.plist: ' + str(eos_framework))
    if not eos_notice or not eos_notice.is_file():
        raise SystemExit('EOS iPad bundle requires ThirdPartySoftwareNotice.txt')
    if not eula.is_file():
        raise SystemExit('EOS iPad bundle requires EULA.txt')
    if eos_config is not None and not eos_config.is_file():
        raise SystemExit('EOS config file does not exist: ' + str(eos_config))
    if fw_dest.exists():
        shutil.rmtree(fw_dest)
    shutil.copytree(eos_framework, fw_dest, ignore=shutil.ignore_patterns('Headers', 'Modules'))
    if eos_config is not None:
        config_dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(eos_config, config_dest)
    (target / 'licenses/EOS').mkdir(parents=True, exist_ok=True)
    shutil.copy2(eula, target / 'licenses/EULA.txt')
    shutil.copy2(eos_notice, target / 'licenses/EOS/ThirdPartySoftwareNotice.txt')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('root', 'target', 'binary', 'frameworks'):
        parser.add_argument('--' + name, type=Path, required=True)
    parser.add_argument('--bundle-id', required=True)
    parser.add_argument('--sdk', choices=('iphoneos', 'iphonesimulator'), required=True)
    parser.add_argument('--sdk-version', required=True)
    parser.add_argument('--minimum', required=True)
    parser.add_argument('--version', default='1.0')
    parser.add_argument('--eos-framework', type=Path)
    parser.add_argument('--eos-config', type=Path)
    parser.add_argument('--eos-notice', type=Path)
    args = parser.parse_args()
    root, target = args.root.resolve(), args.target.resolve()
    if target.suffix != '.app' or target == root or target in root.parents:
        raise SystemExit('Target must be a separate .app bundle')
    icon = root / 'packaging/ipad/icons' / 'warcraft3.png'
    if not icon.is_file():
        raise SystemExit('Missing app icon: ' + str(icon))
    for name in FRAMEWORKS:
        if not (args.frameworks / (name + '.framework') / name).is_file():
            raise SystemExit('Missing framework binary: ' + name)
    if target.exists():
        shutil.rmtree(target)
    target.mkdir(parents=True)
    # Embedded frameworks: the desktop build keeps game/menu/renderer/jass/
    # sheet/shared as separate shared libraries (each with its own FDF parser
    # copy); iOS mirrors that with .framework bundles under Frameworks/.
    frameworks_dir = target / 'Frameworks'
    frameworks_dir.mkdir()
    for name in FRAMEWORKS:
        dest = frameworks_dir / (name + '.framework')
        shutil.copytree(args.frameworks / (name + '.framework'), dest)
        (dest / 'Info.plist').write_bytes(plistlib.dumps(framework_plist(name, args.bundle_id, args.minimum, args.version)))
    shutil.copytree(root / 'share', target / 'share')
    wc3_share = root / 'games/warcraft-3/share'
    if wc3_share.is_dir():
        shutil.copytree(wc3_share, target / 'share/warcraft-3', dirs_exist_ok=True)
    shutil.copy2(args.binary, target / 'warcraft3')
    bundle_eos(root, target, args.eos_framework, args.eos_config, args.eos_notice)
    # Optional local launcher art: game artwork is never committed, so
    # roc.jpg/tft.jpg are copied only when present on the build machine;
    # without them the launcher draws gradient stand-ins.
    for art in ('roc.jpg', 'tft.jpg'):
        source = root / 'packaging/ipad/launcher' / art
        if source.is_file():
            shutil.copy2(source, target / art)
    # Single-size "universal" app icon: actool derives every iPad size from
    # the 1024x1024 source.
    catalog = target.parent / 'AppIcon.xcassets'
    if catalog.exists():
        shutil.rmtree(catalog)
    appicons = catalog / 'AppIcon.appiconset'
    appicons.mkdir(parents=True)
    subprocess.run(['sips', '-s', 'format', 'png', '-z', '1024', '1024', str(icon), '--out', str(appicons / 'icon-1024.png')],
                   check=True, stdout=subprocess.DEVNULL)
    images = [{'idiom': 'universal', 'platform': 'ios', 'size': '1024x1024', 'filename': 'icon-1024.png'}]
    (appicons / 'Contents.json').write_text(json.dumps({'images': images, 'info': {'version': 1, 'author': 'OpenWarcraft3'}}, indent=2))
    partial = target.parent / 'icon-info.plist'
    subprocess.run(['xcrun', '--sdk', args.sdk, 'actool', str(catalog), '--compile', str(target), '--output-partial-info-plist', str(partial), '--app-icon', 'AppIcon', '--target-device', 'ipad', '--minimum-deployment-target', args.minimum, '--platform', args.sdk, '--output-format', 'human-readable-text'], check=True)
    info = plistlib.loads(partial.read_bytes())
    # iOS 27 scene lifecycle (TN3187): apps built with the 27 SDK fail to
    # launch without a scene manifest, and SDL2 2.32 has no scene
    # support. OWWSceneDelegate (packaging/ipad/launcher) records the
    # window scene, attaches SDL's sceneless window to it, and forwards
    # lifecycle callbacks to SDL's app delegate.
    info.update({
        'CFBundleIdentifier': args.bundle_id,
        'CFBundleExecutable': 'warcraft3',
        'CFBundleName': 'warcraft3',
        'CFBundleDisplayName': 'OpenWarcraft3',
        'CFBundleDevelopmentRegion': 'en',
        'CFBundleInfoDictionaryVersion': '6.0',
        'CFBundlePackageType': 'APPL',
        'CFBundleShortVersionString': args.version,
        'CFBundleVersion': args.version if args.version != '1.0' else '1',
        'UIDeviceFamily': [2],
        'MinimumOSVersion': args.minimum,
        'CFBundleSupportedPlatforms': ['iPhoneOS' if args.sdk == 'iphoneos' else 'iPhoneSimulator'],
        'DTPlatformName': args.sdk,
        'DTPlatformVersion': args.sdk_version,
        'DTSDKName': args.sdk + args.sdk_version,
        'LSRequiresIPhoneOS': True,
        'UIRequiredDeviceCapabilities': ['opengles-3'],
        'UIFileSharingEnabled': True,
        'LSSupportsOpeningDocumentsInPlace': True,
        'UILaunchScreen': {},
        'UIRequiresFullScreen': True,
        # iOS Game Mode (prioritized performance, fewer interruptions).
        'GCSupportsGameMode': True,
        'UIStatusBarHidden': True,
        'UIViewControllerBasedStatusBarAppearance': False,
        'UIApplicationSceneManifest': {
            'UIApplicationSupportsMultipleScenes': False,
            'UISceneConfigurations': {
                'UIWindowSceneSessionRoleApplication': [{
                    'UISceneConfigurationName': 'Default Configuration',
                    'UISceneDelegateClassName': 'OWWSceneDelegate',
                }],
            },
        },
        # SDL mouse/trackpad support (iPad pointer, Magic Keyboard trackpad).
        'UIApplicationSupportsIndirectInputEvents': True,
        # Landscape only: with portrait allowed SDL reports a portrait desktop
        # mode and the game renders squeezed into part of the screen.
        'UISupportedInterfaceOrientations': ['UIInterfaceOrientationLandscapeLeft', 'UIInterfaceOrientationLandscapeRight'],
        'UISupportedInterfaceOrientations~ipad': ['UIInterfaceOrientationLandscapeLeft', 'UIInterfaceOrientationLandscapeRight'],
    })
    (target / 'Info.plist').write_bytes(plistlib.dumps(info))
    (target / 'PkgInfo').write_bytes(b'APPL????')
    print('Packaged ' + str(target))


if __name__ == '__main__':
    main()
