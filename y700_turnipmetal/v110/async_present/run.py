#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Experimental SDR/FC8 scheduled callbacks: matched source export and native host replay, NOT target enabled."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess as sp
import sys
import tempfile

HERE = Path(__file__).resolve().parent
FC = HERE.parents[2]
BASE = '1742d13b3c60e24b8de0e1f117b74b914a2fe15b'
ASYNC = 'ade33df5b56ad145a64df4a7e13c2f2c9304c161'
REL = '39d81f482b9b9487c342f113470ca6cd59a47a90'
PATHS = ('driver/CommandBuffer.h', 'driver/CommandBuffer.mm', 'driver/Queue.mm',
         'tests/conformance/cases/CommandBuffers.mm')

def git(repo,*args):
    return sp.check_output(['git','--no-replace-objects','-C',repo,*args],env={
        **os.environ,'GIT_NO_LAZY_FETCH':'1','GIT_ALLOW_PROTOCOL':'','GIT_TERMINAL_PROMPT':'0'})

def text_at(repo,rev,path):
    return git(repo,'show',rev+':'+path).decode()

def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def once(s,a,b):
    if s.count(a)!=1:raise ValueError("unexpected scheduled path: "+a[:76])
    return s.replace(a,b)

def body(s,anchor):
    start=s.index(anchor); opening=s.index('{',start);depth=1
    for end in range(opening+1,len(s)):
        depth+=(s[end]=='{')-(s[end]=='}')
        if not depth:return s[opening:end+1]
    raise ValueError('unterminated method '+anchor)

def pins(repo):
    if git(repo,'rev-parse','HEAD').decode().strip()!=REL or git(repo,'rev-parse',ASYNC+'^').decode().strip()!=BASE:
        raise ValueError("mismatched 1.1 graph")
    if set(git(repo,'diff','--name-only',BASE,ASYNC).decode().splitlines())!=set(PATHS):
        raise ValueError("asynchronous cohort changed")

def prepare(repo,out):
    pins(repo)
    # Existing FC8 exporter deliberately excludes both 10-bit and async; keep its entire rest
    # unchanged. Never combine a 1.1 RGB10 producer with the old panel/DP pixel contract.
    sys.path.insert(0,str(HERE.parent/'formats'))
    try:
        import materialize
        root=out/'sdr-experimental'
        root.mkdir()
        record=materialize.prepare(repo,root)
    finally:sys.path.pop(0)
    if record['userspace_cohort']!=BASE or record['not_enabled'][0]!=ASYNC:
        raise ValueError('unexpected FC8 carrier')
    old=out/'baseline';old.mkdir()
    upstream=out/'upstream';upstream.mkdir()
    for path in PATHS:
        p=root/path
        if sha(p)!=hashlib.sha256(git(repo,'show',BASE+':'+path)).hexdigest():
            raise ValueError('FC8 changed reviewed scheduling member '+path)
        for folder,data in ((old,p.read_bytes()),(upstream,git(repo,'show',ASYNC+':'+path))):
            q=folder/path;q.parent.mkdir(parents=True,exist_ok=True);q.write_bytes(data)
        p.write_bytes((upstream/path).read_bytes())
    # The explicit scheduled event was registered directly on the base class. Track it
    # as well: it is not no-handler compute. Keep its existing block and registration.
    p=root/'driver/CommandBuffer.mm';s=p.read_text()
    old_line='    [super addScheduledHandler:^(id<MTLCommandBuffer>) { event.signaledValue = value; }];'
    p.write_text(once(s,old_line,'    _hasScheduledHandlers = true; // local: a direct base registration is still a scheduled callback\n'+old_line))
    # These non-ABI-dependent C++ consumers and bridge declarations must remain the same.
    for path in ('driver/Queue.h','driver/Submissions.h','driver/Submissions.mm','driver/Retirement.h','driver/MetalSPI.h',
                 'SurfacePixels.h','gpu_abi.h','shader_abi.h','nir_commands.h'):
        if (root/path).read_bytes()!=git(repo,'show',BASE+':'+path):
            raise ValueError('mixed submission/SDR ABI: '+path)
        if git(repo,'show',BASE+':'+path)!=git(repo,'show',ASYNC+':'+path):
            raise ValueError('unexpected coupled ABI change: '+path)
    # Test the actual retirement implementation separately too.
    t=out/'retirement-fixture';(t/'tests').mkdir(parents=True);(t/'driver').mkdir()
    shutil.copyfile(root/'driver/Retirement.h',t/'driver/Retirement.h')
    (t/'tests/retirement.cpp').write_bytes(git(repo,'show',ASYNC+':tests/retirement.cpp'))
    for folder in (old,upstream,t):
        for n in ('LICENSE','NOTICE'):
            shutil.copyfile(root/n,folder/n)
        shutil.copytree(root/'LICENSES',folder/'LICENSES')
    return root,old,upstream,record

def replay_include(folder,which,dest):
    """Translate only ObjC bridge sends + dispatch block syntax. Control flow stays in real method bodies."""
    command=(folder/'driver/CommandBuffer.mm').read_text()
    queue=(folder/'driver/Queue.mm').read_text()
    # A direct, checked translation. Do not replace if/else, lifecycle, or wait predicates.
    reg=body(command,'- (void)addScheduledHandler:')
    reg=once(reg,'[super addScheduledHandler:handler]','registerBase(handler)')
    event=body(command,'- (void)encodeSignalEventScheduled:')
    event=once(event,'[super addScheduledHandler:^(id<MTLCommandBuffer>) { event.signaledValue = value; }];',
               'registerBase([event,value]{event->signaledValue=value;});')
    producer=body(command,'- (void)wasSubmittedAs:')
    producer=once(producer,'[(AdrenoQueue *)self.commandQueue tellScheduled:self since:start error:refusal ?: _recording->failure()]',
                  'queue->tellScheduled(shared_from_this(),start,refusal ? refusal : _recording->failure())')
    finish=body(command,'- (void)finishWithError:')
    finish=once(finish,'[self waitUntilScheduled]','waitUntilScheduled()')
    finish=once(finish,'[(AdrenoQueue *)self.commandQueue commandBufferDidComplete:self startTime:start completionTime:end error:_recording->failure() ?: error]',
                'queue->commandBufferDidComplete(shared_from_this(),start,end,_recording->failure() ? _recording->failure() : error)')
    wait=body(command,'- (void)waitUntilCompleted')
    wait=once(wait,'[self waitUntilScheduled]','waitUntilScheduled()')
    wait=once(wait,'[(AdrenoQueue *)self.commandQueue waitForValue:_value]','queue->waitForValue(_value)')
    wait=once(wait,'[super waitUntilCompleted]','waitCompletedBase()')
    submit=body(queue,'- (void)submitCommitted')
    submit=once(submit,'[self _submitAvailableCommandBuffers]','submitAvailableCommandBuffers()')
    submit_one=body(queue,'- (BOOL)submitCommandBuffer:')
    if which=='baseline':
        submit_one=once(submit_one,'((AdrenoCommandBuffer *)commandBuffer)->_waiter = pthread_self();','commandBuffer->_waiter = currentThread;')
    submit_one=once(submit_one,'[self submitCommitted]','submitCommitted()')
    submit_one=once(submit_one,'[commandBuffer waitUntilScheduled]','commandBuffer->waitUntilScheduled()')
    submit_one=once(submit_one,'return YES','return true')
    schedule=body(queue,'- (void)tellScheduled:')
    send='[commandBuffer didScheduleWithStartTime:start endTime:end error:error]'
    if schedule.count(send)!=2:raise ValueError("missing schedule paths")
    schedule=schedule.replace(send,'commandBuffer->didScheduleWithStartTime(start,end,error)')
    if schedule.count('_handlers = dispatch_queue_create("Metal scheduled handlers", serial);')!=1:
        raise ValueError("missing serial dispatch route")
    if which=='baseline':
        schedule=once(schedule,'commandBuffer.mayHandleHere','commandBuffer->mayHandleHere()')
        schedule=once(schedule,'self->_handling--','this->_handling--')
        schedule=once(schedule,'dispatch_async(_handlers, ^{','dispatch_async(_handlers, [this,commandBuffer,start,end,error]{')
    else:schedule=once(schedule,'dispatch_async(_handlers, ^{','dispatch_async(_handlers, [commandBuffer,start,end,error]{')
    old_present=''
    may=''
    if which=='baseline':
        macro='#define PRESENT(...) { const bool clientHandles = _clientHandles; [super __VA_ARGS__]; _clientHandles = clientHandles; }'
        if command.count(macro)!=1 or command.count('PRESENT(presentDrawable:drawable')!=4:
            raise ValueError('unexpected base presentation wrapper')
        old_present='void presentDrawable(DrawablePtr drawable) { const bool clientHandles = _clientHandles; presentBase(drawable); _clientHandles = clientHandles; }'
        may=body(command,'- (bool)mayHandleHere')
        may='bool mayHandleHere() '+once(may,'pthread_self()','currentThread')
    dest.write_text(f'''// Mechanically adapted actual method bodies from {which}; see run.py.
namespace {which} {{
struct Queue;
struct Command : ModelCommand, std::enable_shared_from_this<Command> {{
  Queue *queue;
  bool _clientHandles=false,_hasScheduledHandlers=false;
  unsigned _waiter=0;
  uint64_t _value=0;
  explicit Command(Queue *q,unsigned id) : ModelCommand(id),queue(q) {{}}
  void addScheduledHandler(Handler handler) override {reg}
  {old_present}
  {may}
  void encodeSignalEventScheduled(std::shared_ptr<Event> event,uint64_t value) {event}
  void wasSubmittedAs(uint64_t value,uint64_t start,Error refusal);
  void finishWithError(Error error);
  void waitUntilCompleted();
}};
struct Queue {{
  std::atomic<uint32_t> _submissionsWanted=0,_handling=0;
  std::shared_ptr<Serial> _handlers;
  std::vector<unsigned> completed, completionErrors;
  std::deque<std::function<void()>> toSubmit;
  uint64_t lastWait=0;
  unsigned submits=0;
  void submitAvailableCommandBuffers() {{
    ++submits;
    auto old=std::move(toSubmit);toSubmit.clear();
    for(auto &f:old)f();
  }}
  void submitCommitted() {submit}
  bool submitCommandBuffer(std::shared_ptr<Command> commandBuffer) {submit_one}
  void tellScheduled(std::shared_ptr<Command> commandBuffer,uint64_t start,Error error) {schedule}
  void commandBufferDidComplete(std::shared_ptr<Command> command,uint64_t start,uint64_t end,Error error) {{
    if(start!=10||end!=11||!command->scheduled)throw Failure("completion before scheduling or range mismatch");
    completed.push_back(command->id);completionErrors.push_back(error ? error->number : 0);command->completed=true;
  }}
  void waitForValue(uint64_t value){{lastWait=value;}}
}};
void Command::wasSubmittedAs(uint64_t value,uint64_t start,Error refusal) {producer}
void Command::finishWithError(Error error) {finish}
void Command::waitUntilCompleted() {wait}
}}
''')

def run_tests(out,forms):
    root,old,upstream,_=forms
    env=dict(os.environ)
    env.setdefault('ASAN_OPTIONS','detect_leaks=0') # runner cannot establish LSan support; never claim leak checking
    flags=['-std=c++20','-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all','-pthread']
    cxx=env.get('Y700_HOST_CXX',env.get('CXX','c++'))
    with tempfile.TemporaryDirectory(prefix='tm110-scheduled-') as tmp:
        w=Path(tmp)
        for folder,name in ((old,'baseline'),(upstream,'upstream'),(root,'candidate')):
            replay_include(folder,name,w/(name+'.inc'))
        s=body((root/'driver/Submissions.mm').read_text(),'void finish(const QueueTimeline &timeline)')
        s=once(s,'@autoreleasepool','')
        s=once(s,'NSError *error =','Error error =')
        s=once(s,'adreno::newestFault(timeline.queue)','timeline.newestFault()')
        s=once(s,'commandBufferError(MTLCommandBufferErrorInternal, @"The GPU hung or faulted in this command buffer")','commandBufferError()')
        s=once(s,'[work finishWithError:error]','work->finishWithError(error)')
        (w/'submitted.inc').write_text(s)
        binary=w/'replay'
        def build():
            sp.run([cxx,*flags,'-I',w,'-I',root/'driver',HERE/'replay.cpp','-o',binary],check=True)
        build()
        p=sp.run([binary],capture_output=True,text=True,timeout=45,check=True,env=env)
        result=json.loads(p.stdout)
        # Falsify acceptance with two actual generated source mutations. Preserve
        # the manifest tree; replay alone must detect an omitted event mark and
        # a wrong fast-path predicate. Neither negative touches the carrier.
        mutants={'missed_event':('driver/CommandBuffer.mm',
                 '    _hasScheduledHandlers = true; // local: a direct base registration is still a scheduled callback\n','',
                 'scheduled event routing mismatch'),
                 'inline_handler':('driver/Queue.mm','if (!commandBuffer->_hasScheduledHandlers)','if (true)',
                 'presentation escaped delayed executor')}
        for name,(target,before,after,message) in mutants.items():
            d=w/name
            for path in ('driver/CommandBuffer.mm','driver/Queue.mm'):
                q=d/path;q.parent.mkdir(parents=True,exist_ok=True);shutil.copyfile(root/path,q)
            q=d/target;q.write_text(once(q.read_text(),before,after))
            replay_include(d,'candidate',w/'candidate.inc')
            build()
            q=sp.run([binary],capture_output=True,text=True,timeout=45,env=env)
            if q.returncode!=1 or message not in q.stderr:
                raise ValueError("negative fixture did not reject expected behavior: "+name+' '+q.stderr[:400])
            result.setdefault('mutations',{})[name]='REJECTED: '+message
        tree=out/'retirement-fixture';binary=w/'retirement'
        sp.run([cxx,*flags,tree/'tests/retirement.cpp','-o',binary],check=True)
        sp.run([binary],check=True,timeout=75,env=env)
    return result

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--graphics110',type=Path,required=True)
    p.add_argument('--out',type=Path,required=True,help='nonexistent directory for explicit experimental source and evidence')
    p.add_argument('--require-target',action='store_true',help='explicitly demand the unverified Apple runtime; must block')
    a=p.parse_args();out=a.out.resolve()
    if out.is_relative_to(FC) or out.is_relative_to(a.graphics110.resolve()):p.error('output must be outside both project and input repository')
    os.environ.update(GIT_NO_LAZY_FETCH='1',GIT_ALLOW_PROTOCOL='',GIT_TERMINAL_PROMPT='0',PYTHONDONTWRITEBYTECODE='1')
    if os.path.lexists(out):raise ValueError('output already exists')
    repo=a.graphics110.resolve()
    pins(repo)
    if a.require_target:
        # Correct known source is not sufficient for a target. No directory,
        # source tree, success report or target binary is published here.
        print('BLOCKED: matching Apple runtime and on-device callback contract unverified')
        return 3
    out.parent.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='.tm110-async-stage-',dir=out.parent) as t:
        stage=Path(t)/'publish';stage.mkdir()
        forms=prepare(repo,stage)
        report={'host':'PASS','base':BASE,'async':ASYNC,'carrier_cohort':forms[-1],
                'experimental_overlay':{'enabled_source_only':[ASYNC],'local_scheduled_event_tracking':True,'10_bit':False},
                'sanitizer_evidence':'ASan/UBSan, no claim for LSan or races',
                'source_manifest':{p.relative_to(forms[0]).as_posix():sha(p) for p in sorted(forms[0].rglob('*')) if p.is_file()},
                'replay':run_tests(stage,forms),'retirement_fixture':'PASS (upstream native C++ suite; 20 x 3000 ordered work + individual scenarios)',
                'target':'BLOCKED: matching Apple runtime and on-device callback contract unverified',
                'default_enabled':False}
        (stage/'async-result.json').write_text(json.dumps(report,indent=2,sort_keys=True)+'\n')
        if os.path.lexists(out):raise ValueError('output appeared while testing')
        stage.rename(out)
    print(json.dumps({k:v for k,v in report.items() if k!='source_manifest'},sort_keys=True))
    return 0
if __name__=='__main__':sys.exit(main())
