"""Make a separate Linux loopback pilot directory from an operator's release."""
import argparse
import json
from pathlib import Path
import shutil


def prepare(source, target):
    config = json.loads((source/'config.json').read_text(encoding='utf8'))
    config.update(ip_addr='::FFFF:127.0.0.1', strict_mode=True, enable_adhocctl=True,
                  adhocctl_max_num_sessions=250, adhocctl_max_num_sessions_per_ip=16,
                  max_num_sessions=4000, max_num_sessions_per_mac=20)
    required = ('aemu_postoffice', 'game_db.json', 'banlist.json', 'social_filter.json')
    if not all((source/name).is_file() for name in required):
        raise ValueError('incomplete server_cpp release')
    target.mkdir(exist_ok=False)
    for name in required:
        shutil.copy2(source/name, target/name)
    if (source/'http_assets').is_dir():
        shutil.copytree(source/'http_assets', target/'http_assets')
    (target/'config.json').write_text(json.dumps(config, indent=4)+'\n', encoding='utf8')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('target', type=Path)
    args = parser.parse_args()
    prepare(args.source, args.target)
