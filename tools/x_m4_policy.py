"""M4 gate policy v2: candidate validity independent of comparator resource failures."""
import math

def valid_record(r,seconds,cap,checker_seconds,expected=None):
    if not isinstance(r,dict) or r.get('issue') or r.get('issue_kind'):return False
    result=r.get('result')
    elapsed=r.get('elapsed')
    size=r.get('proof_bytes')
    if not isinstance(elapsed,(int,float)) or not math.isfinite(elapsed) or elapsed<0:return False
    if not isinstance(size,int) or not 0<=size<=cap:return False
    if result in ('SAT','UNSAT'):
        v=r.get('verification') or {}
        t=v.get('elapsed')
        return (r.get('verified') is True and r.get('eligible') is True and
                v.get('verified') is True and not v.get('timed_out') and
                isinstance(t,(int,float)) and math.isfinite(t) and 0<=t<=checker_seconds and
                elapsed<=seconds and not r.get('timed_out') and
                (expected not in ('sat','unsat') or result.lower()==expected))
    if r.get('verified') or r.get('eligible'):return False
    if result=='TIMEOUT':return r.get('timed_out') is True
    if result=='UNKNOWN':return r.get('exit_code')==0 and not r.get('timed_out')
    return False

def evaluate(rows,names,native,seconds,cap,checker_seconds,expected_count):
    """Report each arm, retain all errors, block promotion, fail closed on shared integrity."""
    coverage=len(rows)==expected_count and len({r.get('identity',{}).get('gbd_hash') for r in rows})==expected_count
    shared=coverage and all(r.get('resolved') and not r.get('error') for r in rows)
    contradictions=[]
    for row in rows:
        recs=row.get('records',{})
        truths={r.get('result') for r in recs.values() if r.get('verified') and r.get('result') in ('SAT','UNSAT')}
        if len(truths)>1:contradictions.append(row['identity']['gbd_hash'])
    shared=bool(shared and not contradictions)
    arm={}
    for name in names:
        present=sum(name in row.get('records',{}) for row in rows)
        records=[row.get('records',{}).get(name,{}) for row in rows]
        checks=[valid_record(r,seconds,cap,checker_seconds,row.get('identity',{}).get('expected')) for row,r in zip(rows,records)]
        claims=sum(r.get('result') in ('SAT','UNSAT') or any(s in ('s SATISFIABLE','s UNSATISFIABLE') for s in r.get('status_lines',[])) for r in records)
        unverified=sum((r.get('result') in ('SAT','UNSAT') or any(s in ('s SATISFIABLE','s UNSATISFIABLE') for s in r.get('status_lines',[]))) and not r.get('verified') for r in records)
        solved=sum(ok and r.get('eligible') is True for r,ok in zip(records,checks))
        arm[name]={'observations':present,'solved':solved,'definitive_claims':claims,'unverified_claims':unverified,
                   'errors':sum(not ok for ok in checks),'all_records_valid':coverage and all(checks),
                   'par2':sum(r['elapsed'] if ok and r.get('eligible') else 2*seconds for r,ok in zip(records,checks))/expected_count}
    losses=[]
    for row in rows:
        recs=row.get('records',{});base=recs.get('scheduler',{});candidate=recs.get('hybrid',{})
        if valid_record(base,seconds,cap,checker_seconds,row.get('identity',{}).get('expected')) and base.get('eligible') and not candidate.get('eligible'):
            losses.append(row['identity']['gbd_hash'])
    candidate_pass=shared and arm['hybrid']['all_records_valid'] and not losses
    native_result={'candidate':'hybrid','candidate_passed':candidate_pass,'paired_scheduler_losses':losses,
                   'arms':{n:arm[n] for n in native}}
    official={n:arm[n] for n in names if n not in native}
    return {'policy_version':2,'shared_integrity_passed':shared,'verified_contradictions':contradictions,
            'all_observations_present':coverage and all(set(r.get('records',{}))==set(names) for r in rows),
            'native_qualification':native_result,'comparators':official,
            'all_comparator_records_valid':all(r['all_records_valid'] for r in official.values()),
            'candidate_passed':candidate_pass,'general_sota_established':False,'promotion_authorized':False}
