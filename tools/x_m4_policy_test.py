"""Adversarial separation of native, official, and shared integrity gates."""
from copy import deepcopy
from x_m4_policy import evaluate
N=['default','x','scheduler','compact','hybrid'];O=['official'];NAMES=N+O
def sat():
    return dict(result='SAT',elapsed=3,proof_bytes=0,eligible=True,verified=True,timed_out=False,exit_code=10,
                verification=dict(verified=True,elapsed=2,timed_out=False))
def timeout():
    return dict(result='TIMEOUT',elapsed=60.01,proof_bytes=12,eligible=False,verified=False,timed_out=True,exit_code=-9)
def fixture():
    return [dict(identity=dict(gbd_hash=str(i),expected='sat'),resolved={'sha':'pinned'},records={n:sat() for n in NAMES}) for i in range(2)]
def check(rows):return evaluate(rows,NAMES,N,60,2**31,300,2)
def main():
    a=fixture();assert check(a)['candidate_passed']
    a[0]['records']['official']=dict(result='ERROR',issue='allocation failure',verified=False,eligible=False)
    g=check(a);assert g['candidate_passed'] and not g['all_comparator_records_valid']
    a[0]['records']['scheduler']=dict(result='ERROR',issue='bad_alloc')
    assert check(a)['candidate_passed'] and not check(a)['native_qualification']['arms']['scheduler']['all_records_valid']
    b=deepcopy(a);b[0]['records']['hybrid']=dict(result='ERROR',issue='bad_alloc');assert not check(b)['candidate_passed']
    b=deepcopy(a);b[0]['records']['hybrid']['verified']=False;assert not check(b)['candidate_passed']
    b=deepcopy(a);b[0]['records']['hybrid']['verification']['elapsed']=301;assert not check(b)['candidate_passed']
    b=deepcopy(a);b[0]['records']['hybrid']['proof_bytes']=2**31+1;assert not check(b)['candidate_passed']
    b=deepcopy(a);b[0]['records']['official']=sat();b[0]['records']['official']['result']='UNSAT';assert not check(b)['candidate_passed']
    b=deepcopy(a);del b[0]['records']['official'];assert check(b)['candidate_passed'] and not check(b)['all_observations_present']
    b=deepcopy(a);del b[0]['records']['hybrid'];assert not check(b)['candidate_passed']
    b=fixture();b[0]['records']['hybrid']=timeout();assert not check(b)['candidate_passed']
    b[0]['records']['scheduler']=timeout();assert check(b)['candidate_passed']
    b=deepcopy(a);b[0]['resolved']=None;assert not check(b)['candidate_passed']
    b=deepcopy(a);b[0]['records']['hybrid']['verification']['verified']=False;assert not check(b)['candidate_passed']
    b=deepcopy(a);b[0]['identity']['expected']='unsat';assert not check(b)['candidate_passed']
    print('PASS M4 policy: 14 positive/negative scenarios')
if __name__=='__main__':main()
