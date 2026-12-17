"""Exercise marker startup races and partial DB8/Activity Manager failures."""
import sys
import tempfile
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'manager'))
import nrmgr as m

ok = 'diagnostic\n{"returnValue":true}\n'
failed = '{"returnValue":false,"kind":{"returnValue":true},"activity":{"returnValue":false}}'
missing = '{"returnValue":false,"errorText":"service is not running."}'


def simulate(replies):
    with tempfile.TemporaryDirectory() as d, patch.object(m, 'D', d), \
            patch.object(m, 'lunapub', side_effect=replies) as call, \
            patch.object(m, 'installed', return_value=[{'id': m.PREFIX + 'one'}]), \
            patch.object(m, '_usb_conf_id', return_value=None), \
            patch.object(m, 'app_version', return_value='1.1.3'), \
            patch.object(m.time, 'sleep'), patch.object(m, 'log') as log:
        m._cleanup_helper_sync()
        assert call.call_count == len(replies)
        messages = [args[0][0] for args in log.call_args_list]
        assert 'cleanup helper:' not in messages, log.call_args_list
        return messages[-1]


assert 'did not answer' in simulate([failed, missing, ''])
assert 'armed, 1 apps' in simulate([missing, '', ok, failed, ok])
assert 'unable to confirm' in simulate([ok] + [failed] * 5)
assert not m._arm_ok('broken {"returnValue":true}')
print('Cleanup sync checks passed')
