"""Strict opt-in format dispatch. A solver claim never substitutes for checking."""
import benchmark

def lrat_authorized(flags,stats):
    """Explicit parity, or the Hybrid selector's historical X lane only."""
    if '--experimental-x-hybrid' in flags:
        return stats.get('hybrid_route')==1 and stats.get('compact_path')==0
    return '--experimental-parity-lrat' in flags

def verify_native_unsat(drat,lrat,cnf,proof,timeout,stats,allow_lrat):
    def fail(reason):
        return False,{'exit_code':None,'stdout':'','stderr':reason,'proof_format':'invalid'}
    if not proof.is_file():return fail('missing proof')
    with proof.open('rb') as f: prefix=f.read(1)
    if stats.get('proof_bytes')!=proof.stat().st_size:return fail('proof byte mismatch')
    fmt=stats.get('proof_format')
    if fmt=='lrat':
        if not allow_lrat or stats.get('parity_refuted')!=1 or stats.get('conflicts')!=0 or prefix not in b'123456789' or not prefix:
            return fail('LRAT not authorized or invalid format/telemetry')
        rec=benchmark.run_cmd([str(lrat),str(cnf),str(proof)],timeout,4*1024**3)
        ok=not rec['timed_out'] and not rec['crashed'] and rec['exit_code']==0 and 'c VERIFIED' in rec['stdout'].splitlines()
        rec['proof_format']='lrat';return ok,rec
    if fmt!='drat' or prefix not in (b'a',b'd'):
        return fail('invalid native binary DRAT format')
    if allow_lrat and stats.get('parity_refuted')==1:
        return fail('algebraic proof not emitted in requested LRAT format')
    ok,rec=benchmark.verify_unsat(drat,cnf,proof,timeout)
    rec['proof_format']='drat';return ok,rec
