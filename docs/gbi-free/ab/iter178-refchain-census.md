# iter 178 — the `ref=` (reference chain) and `sub=` (operand-substitution) census fields

Three boots, all `tools/ralph_emu_check.sh --no-build`, guest cfg `warp 2000 / debug 1 /
capture_frame 300 / native s1,s2,s3,s4,s5,s7`. The first two are the INSTRUMENT'S OWN debugging (kept
because the defect they caught is the interesting part of this iteration); the third is the reading
that stands.

## 1. First boot: the field reads 0 on every draw (the defect)

```
[tgfx3ds] natdraw mat=1 cc=12 nst=3 unsup=0 sub=1 oob=0 blend=0 6/7 dep=1/1 cull=0 at=0/0 zc=0 fog=1 tex=1 au=0 as=1 ref=0 lit=0
[tgfx3ds] natdraw mat=3 cc=13 nst=3 unsup=0 sub=0 oob=0 blend=1 6/7 dep=1/1 cull=0 at=1/192 zc=0 fog=1 tex=1 au=0 as=0 ref=0 lit=0
[tgfx3ds] natdraw mat=29 cc=13 nst=3 unsup=0 sub=0 oob=0 blend=0 6/7 dep=1/1 cull=0 at=0/0 zc=0 fog=1 tex=1 au=0 as=0 ref=0 lit=1
```

`sub=` is already live (`1` on cc=12, `0` on cc=13), but `ref=0` on a combiner whose cycle 1 does name
the shade is not a possible reading — 0 means "the reference's `env` chain, i.e. no cycle-1 INPUT_2".

## 2. Second boot: the instrument instrumented (staging-time value + the raw selector row)

```
[tgfx3ds]  refstage i=1 cc=12 ref=0 n=24 ncyc=2 sz=772
[tgfx3ds]  refstage i=2 cc=12 ref=0 n=6 ncyc=2 sz=772
[tgfx3ds]  refstage i=3 cc=13 ref=0 n=48 ncyc=2 sz=772
[tgfx3ds]  refstage i=4 cc=13 ref=0 n=96 ncyc=2 sz=772
[tgfx3ds]  refstage i=5 cc=12 ref=0 n=120 ncyc=2 sz=772
[tgfx3ds]  refstage i=6 cc=12 ref=0 n=144 ncyc=2 sz=772
[tgfx3ds]  selr ncyc=2 row=2,1,13,1,2,1,0,1,0,31,4,31,7,7,7,4
```

The row contains `SHADE` (4) at `sel[10]` (rgb cycle 1) and `sel[15]` (alpha cycle 1); the plan was
built with two cycles (`nst=3` = 2 cycles + the fog stage). So a `0` could only come from the guard —
the field had been declared as a cycle COUNT (`ncyc < 2`) and was being passed the planner's FLAG
(`s_cycle_2cyc`, 0/1), which is 1 for two cycles. Cost of not printing the value where it is
computed: two boots.

## 3. Third boot: the reading that stands (and its inertness proof)

```
[tgfx3ds] natdraw mat=1 cc=12 nst=3 unsup=0 sub=1 oob=0 blend=0 6/7 dep=1/1 cull=0 at=0/0 zc=0 fog=1 tex=1 au=0 as=1 ref=1 lit=0
[tgfx3ds] natdraw mat=2 cc=12 nst=3 unsup=0 sub=1 oob=0 blend=0 6/7 dep=1/1 cull=0 at=0/0 zc=0 fog=1 tex=1 au=0 as=1 ref=1 lit=0
[tgfx3ds] natdraw mat=3 cc=13 nst=3 unsup=0 sub=0 oob=0 blend=1 6/7 dep=1/1 cull=0 at=1/192 zc=0 fog=1 tex=1 au=0 as=0 ref=0 lit=0
[tgfx3ds] natdraw mat=4 cc=13 nst=3 unsup=0 sub=0 oob=0 blend=1 6/7 dep=1/1 cull=0 at=1/192 zc=0 fog=1 tex=1 au=0 as=0 ref=0 lit=0
[tgfx3ds] natdraw mat=5 cc=12 nst=3 unsup=0 sub=1 oob=0 blend=0 6/7 dep=1/1 cull=0 at=0/0 zc=0 fog=1 tex=1 au=0 as=1 ref=2 lit=0
[tgfx3ds] natdraw mat=6 cc=12 nst=3 unsup=0 sub=1 oob=0 blend=0 6/7 dep=1/1 cull=0 at=0/0 zc=0 fog=1 tex=1 au=0 as=1 ref=2 lit=0
[tgfx3ds] natdraw mat=7 cc=12 nst=3 unsup=0 sub=1 oob=0 blend=0 6/7 dep=1/1 cull=0 at=0/0 zc=0 fog=1 tex=1 au=0 as=1 ref=2 lit=0
[tgfx3ds] natdraw mat=8 cc=12 nst=3 unsup=0 sub=1 oob=0 blend=0 6/7 dep=1/1 cull=0 at=0/0 zc=0 fog=1 tex=1 au=0 as=1 ref=1 lit=0
[tgfx3ds] natdraw mat=9 cc=12 nst=3 unsup=0 sub=1 oob=0 blend=0 6/7 dep=1/1 cull=0 at=0/0 zc=0 fog=1 tex=1 au=0 as=1 ref=2 lit=0
[tgfx3ds] natdraw mat=10 cc=12 nst=3 unsup=0 sub=1 oob=0 blend=0 6/7 dep=1/1 cull=0 at=0/0 zc=0 fog=1 tex=1 au=0 as=1 ref=2 lit=0
[tgfx3ds] natdraw mat=12 cc=13 nst=3 unsup=0 sub=0 oob=0 blend=0 6/7 dep=1/1 cull=0 at=0/0 zc=0 fog=1 tex=1 au=0 as=0 ref=0 lit=0
[tgfx3ds] natdraw mat=13 cc=13 nst=3 unsup=0 sub=0 oob=0 blend=0 6/7 dep=1/1 cull=0 at=0/0 zc=0 fog=1 tex=1 au=0 as=0 ref=0 lit=0
[tgfx3ds] natdraw mat=29 cc=13 nst=3 unsup=0 sub=0 oob=0 blend=0 6/7 dep=1/1 cull=0 at=0/0 zc=0 fog=1 tex=1 au=0 as=0 ref=0 lit=1
[tgfx3ds] natdraw mat=30 cc=13 nst=3 unsup=0 sub=0 oob=0 blend=0 6/7 dep=1/1 cull=0 at=0/0 zc=0 fog=1 tex=1 au=0 as=0 ref=0 lit=1
[tgfx3ds] natdraw mat=31 cc=13 nst=3 unsup=0 sub=0 oob=0 blend=0 6/7 dep=1/1 cull=0 at=0/0 zc=0 fog=1 tex=1 au=0 as=0 ref=0 lit=1
```

Both `ref` values occur for the SAME combiner in the SAME frame — mats 1/2/8 are `ref=1` (`envC`, the
batch's shade lane is constant) and mats 5/6/7/9/10 are `ref=2` (`envS`, it varies). The reference's
chain is therefore per-BATCH, not per-material, and the native arm has no counterpart to it.

### Inertness

The change adds two printed fields and one counter; it must not move a pixel. The capture written by
this boot is **md5 `9a9100fa63e0bcd313c47465b5ca1a13`**, which is exactly the arm-B md5 recorded for
the standing configuration in `ab/AB-3DS.md` (rows at 03:23Z and 04:37Z). Inertness is therefore a
md5 equality against the committed baseline, not an inspection.
