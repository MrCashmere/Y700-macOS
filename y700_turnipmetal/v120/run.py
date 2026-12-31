# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""Y700 FC opt-in 1.2.0 source-only validation. No target, install or release path."""
import argparse,sys
from pathlib import Path
import stage
def main():
    ap=argparse.ArgumentParser(description=__doc__);ap.add_argument('action',choices=('stage','bugs'))
    for k in ('system','graphics','mesa','out'):ap.add_argument('--'+k,type=Path,required=True)
    a=ap.parse_args();o=a.out.resolve()
    if a.out.is_symlink():ap.error('new direct output required')
    if a.action=='stage':r=stage.stage(a.system.resolve(),a.graphics.resolve(),a.mesa.resolve(),o);print(f"FC source: {len(r['patches'])} Mesa patches; target NOT BUILT")
    else:
        import audit
        audit.main(a)
if __name__=='__main__':main()
