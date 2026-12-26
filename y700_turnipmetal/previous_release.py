# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Recognize pre-0.15.0 identities only on exact, independently verified TM03 images."""
import os
import thermal

# ba5f15c verified seven additional builds. Their old system and menu
# versions are independent of the original five images' graphics policy.
CANDIDATES = {
    ('144', 'base'): 'a93499761de18988a18dbcbb6bb236ca7fa6311ec60b0918ff4024b84d1a95bf',
    ('144', 'safe'): '7f3df523c6f1636cf681909b3a19252b29f42ca71f2c2b1111d462b8e65bdfe1',
    ('144', 'charge'): '6a5a96419889b3c0e6e3e003c988409966653ded0c7e6082f4107d7ae2d2df16',
    ('144', 'panel'): '394d84aeaff581d306b107fc6cadc650787e63481175e64687ac096dddbb8257',
    ('144', 'full'): '2341ac9e68b5ffaedc08a5357137ea1f77f8df85c8a552e23f9016b77cf1b5a4',
    ('gpio', 'panel'): 'bc75db70968eb1916024d72b59909e63c72f8b4d1b3face4c5f50981f2d0f3e2',
    ('burst', 'panel'): 'b5b37c9ff90999bd456a997a485f7749bfb5aca02b364e3724d019a2836b9065',
}


def matches(archive):
    if not archive or not os.environ.get('Y700_TM03'):
        return False
    profile, digest = archive
    panel = os.environ.get('Y700_TM03_PANEL_144')
    touch = os.environ.get('Y700_TOUCH_VARIANT')
    if profile not in ('base', 'safe', 'charge', 'panel', 'full') or not digest:
        return False
    if panel and touch:
        return False
    if not panel and not touch:
        return thermal.historical(archive)
    if not panel and touch not in ('gpio', 'burst'):
        return False
    return CANDIDATES.get(('144' if panel else touch, profile)) == digest
