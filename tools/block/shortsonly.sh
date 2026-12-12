k=$1; cd "$(dirname "$0")"; O=../body$k; W=../body$k/work; T=../bt/torso$k.f1; SK=../bt/shorts$k.f1
for f in $W/c-*-bcloth-msh.f1; do n=$(basename $f); n=${n#c-}; python3 weld.py ../rest/$n $W/b-$n $W/c-$n >/dev/null && python3 skinfloor.py $W/c-$n $T $W/c-$n 4 0.86 >/dev/null && python3 shortsweights.py $W/c-$n $SK $O/cap$k-$n >/dev/null || echo FAIL $n; done; echo shorts $k redone
