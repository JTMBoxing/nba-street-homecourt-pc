#!/bin/bash
# allbodies.sh <k 1..5> : every store piece for body shape k -> ../body<k>/cap<k>-<piece>.f1   (inputs: ../bt = the game's own torso / top / shorts per shape,
# ../final + ../final2 = pieces fitted to shape 0, ../jm ../rest ../acc2 = the NBA source meshes, ../accm/fit.log = side of each accessory)
k=$1; cd "$(dirname "$0")"; O=../body$k; W=../body$k/work; mkdir -p $O $W $W/lifted
T=../bt/torso$k.f1; S0=../bt/shorts0.f1; SK=../bt/shorts$k.f1
# 1 shorts
for f in ../final2/cap-*-bcloth-msh.f1; do b=$(basename $f); n=${b#cap-}; m=0.006; case $n in ae5-*) m=0.0;; esac
  python3 bodycarry.py $f $S0 $SK $W/a-$n >/dev/null && MARGIN=$m python3 capshorts.py $W/a-$n $SK $W/b-$n >/dev/null && python3 weld.py ../rest/$n $W/b-$n $W/c-$n >/dev/null && python3 skinfloor.py $W/c-$n $T $W/c-$n 4 0.86 >/dev/null && python3 shortsweights.py $W/c-$n $SK $O/cap$k-$n >/dev/null || echo "FAIL shorts $n"; done
python3 - $O $W $SK <<'P'
import sys,glob,os; sys.path.insert(0,'.')
import numpy as np
from fixnrm import load
O,W,SK=sys.argv[1:4]
for f in glob.glob(O+'/cap*-bcloth-msh.f1')+[SK]:
    d,B,g=load(f); V=g('Common_Position','<f4').reshape(-1,3).astype(float).copy(); lo=V[:,1].min()
    if 0.3<=lo<=0.56 and 1.0<=V[:,1].max()<=1.4 and len(V)>=400:
        s=(1.05-(lo+0.07))/(1.05-lo); m=V[:,1]<1.05; V[m,1]=1.05-(1.05-V[m,1])*s
    o=B['Common_Position'][4]; d[o:o+len(V)*12]=V.astype('<f4').tobytes(); open(W+'/lifted/'+os.path.basename(f),'wb').write(bytes(d))
P
# 2 jerseys, tees, undershirts
for f in ../final/cap-*-jersey-msh.f1 ../final/cap-*-tee-msh.f1 ../final/cap-*-shirt-msh.f1; do b=$(basename $f); n=${b#cap-}
  src=../jm/$n; [ -f $src ] || src=../rest/$n
  python3 bodycarry.py $f ../bt/torso0.f1 $T $W/a-$n uv >/dev/null || { echo "FAIL carry $n"; continue; }
  case $n in *jersey*) python3 hemfit.py $W/a-$n $src $W/b-$n $W/lifted/*.f1 >/dev/null || echo "FAIL hem $n";; *) cp $W/a-$n $W/b-$n;; esac
  python3 weld.py $src $W/b-$n $O/cap$k-$n >/dev/null || echo "FAIL weld $n"; done
# 3 arm / leg pieces: fitted straight onto this body's skin
grep -E "^[a-z0-9]+-[a-z0-9-]+-msh +[LRB] " ../accm/fit.log | while read n side rest; do [ -f ../acc2/$n.f1 ] && { python3 capfit.py ../acc2/$n.f1 $T $O/cap$k-$n.f1 $side >/dev/null 2>&1 || echo "FAIL acc $n"; }; done
echo "body $k done: $(ls $O/*.f1 | wc -l) pieces"
