# iter 179 — const-register VALUE join (verbatim tool output)

Command: `python3 tools/cc_const_compare.py --const-values` at HEAD e314fd5 (+ this iteration's tool edit).
Recorded material: `mat prim=000000ff env=ffffffff fog=000000 fa=-1` (findings/3ds6-the-light-set-is-refuted-and-the-cc13-plan-is-correct.md §2).

```
cc_const_compare.py — per-OPERAND decode of the two band-owner combiners.
prim/env are NOT needed for the operand comparison (they only set a folded constant's VALUE;
the question here is WHICH register each operand reads).

assumed material: have_tex1=0  (the recorded band owners mat 10/11 are cc=12 fl=00000005 => TGFX_MF_TEX1 clear)

=== cc=12  G_CC_TRILERP__G_CC_MODULATERGB2 ===
  reference INPUT numbering : rgb={'LOD_FRACTION': 'IN1', 'SHADE': 'IN2'}
                              alpha={'LOD_FRACTION': 'IN1', 'SHADE': 'IN2'}
  reference uses INPUT_2    : any=True  cycle-1=True  => chainSel in ['envS', 'envC'] (never 'env' when cycle-1 uses INPUT_2)
  native have_tex1          : 0  (TEXEL1 collapses to TEXEL0)
  --- reference chain 'envS' (INPUT_2 varies across the batch) ---
    cyc0 rgb   sel=['TEXEL1', 'TEXEL0', 'LOD_FRACTION', 'TEXEL0']  func INTERPOLATE/INTERPOLATE  [COLLAPSED, NEUTRAL(t,t,f)]
      op0: native TEXEL1        as texel0   | reference TEXEL1        as texel1   => COLLAPSED
      op1: native TEXEL0        as texel0   | reference TEXEL0        as texel0   => SAME
      op2: native SHADE         as primary  | reference LOD_FRACTION  as const    => NEUTRAL(t,t,f)
    cyc0 alpha sel=['TEXEL1', 'TEXEL0', 'LOD_FRACTION', 'TEXEL0']  func INTERPOLATE/INTERPOLATE  [COLLAPSED, NEUTRAL(t,t,f)]
      op0: native TEXEL1        as texel0   | reference TEXEL1        as texel1   => COLLAPSED
      op1: native TEXEL0        as texel0   | reference TEXEL0        as texel0   => SAME
      op2: native SHADE         as primary  | reference LOD_FRACTION  as const    => NEUTRAL(t,t,f)
    cyc1 rgb   sel=['COMBINED', 'ZERO', 'SHADE', 'ZERO']  func MODULATE/MODULATE  [ok]
      op0: native COMBINED      as prev     | reference COMBINED      as prev     => SAME
      op1: native SHADE         as primary  | reference SHADE         as primary  => SAME
    cyc1 alpha sel=['ZERO', 'ZERO', 'ZERO', 'SHADE']  func REPLACE/REPLACE  [ok]
      op0: native SHADE         as primary  | reference SHADE         as primary  => SAME
  --- reference chain 'envC' (INPUT_2 flat) ---
    cyc0 rgb   sel=['TEXEL1', 'TEXEL0', 'LOD_FRACTION', 'TEXEL0']  func INTERPOLATE/INTERPOLATE  [COLLAPSED, NEUTRAL(t,t,f)]
      op0: native TEXEL1        as texel0   | reference TEXEL1        as texel1   => COLLAPSED
      op1: native TEXEL0        as texel0   | reference TEXEL0        as texel0   => SAME
      op2: native SHADE         as primary  | reference LOD_FRACTION  as primary  => NEUTRAL(t,t,f)
    cyc0 alpha sel=['TEXEL1', 'TEXEL0', 'LOD_FRACTION', 'TEXEL0']  func INTERPOLATE/INTERPOLATE  [COLLAPSED, NEUTRAL(t,t,f)]
      op0: native TEXEL1        as texel0   | reference TEXEL1        as texel1   => COLLAPSED
      op1: native TEXEL0        as texel0   | reference TEXEL0        as texel0   => SAME
      op2: native SHADE         as primary  | reference LOD_FRACTION  as primary  => NEUTRAL(t,t,f)
    cyc1 rgb   sel=['COMBINED', 'ZERO', 'SHADE', 'ZERO']  func MODULATE/MODULATE  [EQUIV(flat batch)]
      op0: native COMBINED      as prev     | reference COMBINED      as prev     => SAME
      op1: native SHADE         as primary  | reference SHADE         as const    => EQUIV(flat batch)
    cyc1 alpha sel=['ZERO', 'ZERO', 'ZERO', 'SHADE']  func REPLACE/REPLACE  [EQUIV(flat batch)]
      op0: native SHADE         as primary  | reference SHADE         as const    => EQUIV(flat batch)

=== cc=13  G_CC_ROB_LIGHTED_TEXTURE__G_CC_FXMODE_NONE ===
  reference INPUT numbering : rgb={'SHADE': 'IN1'}
                              alpha={'PRIMITIVE': 'IN1'}
  reference uses INPUT_2    : any=False  cycle-1=False  => chainSel in ['env'] (never 'env' when cycle-1 uses INPUT_2)
  native have_tex1          : 0  (TEXEL1 collapses to TEXEL0)
  --- reference chain 'env' (no cycle-1 INPUT_2) ---
    cyc0 rgb   sel=['TEXEL0', 'ZERO', 'SHADE', 'ZERO']  func MODULATE/MODULATE  [ok]
      op0: native TEXEL0        as texel0   | reference TEXEL0        as texel0   => SAME
      op1: native SHADE         as primary  | reference SHADE         as primary  => SAME
    cyc0 alpha sel=['TEXEL0', 'ZERO', 'PRIMITIVE', 'ZERO']  func MODULATE/MODULATE  [EQUIV(flat)]
      op0: native TEXEL0        as texel0   | reference TEXEL0        as texel0   => SAME
      op1: native PRIMITIVE     as const    | reference PRIMITIVE     as primary  => EQUIV(flat)
    cyc1 rgb   sel=['ZERO', 'ZERO', 'ZERO', 'COMBINED']  func REPLACE/REPLACE  [ok]
      op0: native COMBINED      as prev     | reference COMBINED      as prev     => SAME
    cyc1 alpha sel=['ZERO', 'ZERO', 'ZERO', 'COMBINED']  func REPLACE/REPLACE  [ok]
      op0: native COMBINED      as prev     | reference COMBINED      as prev     => SAME

SUMMARY: no TOKEN-level difference on any chain the reference can pick

=== const-register VALUE join — cc=13  G_CC_ROB_LIGHTED_TEXTURE__G_CC_FXMODE_NONE ===
  material  prim=000000ff  env=ffffffff  (recorded: mat prim=000000ff env=ffffffff, iter 156 §2 dump)
  cyc0  native=ff000000  reference=ffffffff  [READ-HALF SAME]  const sources native rgb=- alpha=['PRIMITIVE'] / reference rgb=- alpha=-  UNUSED half differs: rgb
  cyc1  native=ffffffff  reference=ffffffff  [READ-HALF SAME]  const sources native rgb=- alpha=- / reference rgb=- alpha=-

VALUE SUMMARY: every READ half of every stage constant is bit-identical; only unread halves differ
```
