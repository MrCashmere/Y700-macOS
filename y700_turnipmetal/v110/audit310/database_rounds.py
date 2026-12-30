# SPDX-License-Identifier: LicenseRef-MITNC-1.1
import ctypes as C
import struct

def run(c):
    lib,typed,p,U,Res,db,row,A,B=[c[k] for k in ('lib','typed','p','U','Resource','db','row','A','B')]
    find=typed(lib,'qcom_cmd_db_find',C.c_int,p,C.c_size_t,C.c_char_p,C.POINTER(Res))
    idx=typed(lib,'qcom_rpmh_level_index',C.c_int,C.POINTER(Res),U,C.POINTER(U))
    def look(data,name=b'cx.lvl'):
        out=Res();out.address=0x9876
        ret=find(bytes(data),len(data),name,C.byref(out))
        return ret,out.address,list(out.levels)[:out.count]
    def ix(levels,levels_to_try):
        v=Res();v.count=len(levels);v.levels[:len(levels)]=levels
        result=[]
        for n in levels_to_try:
            got=U(0x9876);ret=idx(C.byref(v),n,C.byref(got));result.append((ret,got.value))
        return result
    def r(t,got,want):row(t,'emitted production QcomRpmh.c: qcom_cmd_db_find/qcom_rpmh_level_index; synthetic wire bytes',got,want)
    r('Exact named lookup decodes little-endian address and every 16-bit level',look(db([(b'cx.lvl',0x87654321,[0,0x1234,0x2345,0xabcd])])),(0,0x87654321,[0,0x1234,0x2345,0xabcd]))
    r('Missing resource leaves caller-owned output unchanged',look(db(),b'absent'),(-2,0x9876,[]))
    b=db();b[4]=0;r('Unrecognized database magic returns NoDb',look(b),(-1,0x9876,[]))
    r('Short header is rejected before any slave traversal',look(db()[:143]),(-1,0x9876,[]))
    r('Exact 144-byte empty database is valid and reports missing',look(db([])[:144]),(-2,0x9876,[]))
    b=db(slave=7);r('All eight populated slave descriptors can be traversed',look(b),(0,A,[0,88,105]))
    struct.pack_into('<H',b,8+16*4,0);r('Zero slave terminator stops before later descriptors',look(b),(-2,0x9876,[]))
    r('Full eight-character wire resource IDs do not require a terminator',look(db([(b'abcdefgh',B,[0,3])]),b'abcdefgh'),(0,B,[0,3]))
    r('Padded short names do not prefix-match a longer wire ID',look(db([(b'cx.lvlX',A,[0,4])])),(-2,0x9876,[]))
    b=db();struct.pack_into('<H',b,10,890);r('Incomplete record array fails without modifying output',look(b),(-3,0x9876,[]))
    b=db();struct.pack_into('<I',b,160,0);r('A matching record cannot publish zero as a usable address',look(b),(-3,0x9876,[]))
    r('Auxiliary list ending at last available byte is decoded',look(db([(b'cx.lvl',A,[0,8,9])])[:406]),(0,A,[0,8,9]))
    r('Truncated auxiliary span is rejected without partial resource',look(db([(b'cx.lvl',A,[0,8,9])])[:405]),(-3,0x9876,[]))
    r('Zero-length auxiliary data publishes address but no levels',look(db([(b'cx.lvl',A,[])])),(0,A,[]))
    r('Populated table stops at interior zero padding',look(db([(b'cx.lvl',A,[0,7,91,0,321])])),(0,A,[0,7,91]))
    r('At most 16 supported levels are copied even when table has more',look(db([(b'cx.lvl',A,list(range(22)))])),(0,A,list(range(16))))
    r('Empty table returns NoLevel and leaves caller-owned index untouched',ix([], [0,0xffffffff]),[(-4,0x9876)]*2)
    r('Zero request always maps to index zero even for nonzero first threshold',ix([10,40,90],[0]),[(0,0)])
    levels=[0,10,30,30,57,120];requests=list(range(0,123))
    r('Ceiling mapping picks first qualifying duplicate and saturates past maximum',ix(levels,requests),[(0,next((i for i,v in enumerate(levels) if v>=n),len(levels)-1)) for n in requests])
    r('Full u32 request selects largest table index without narrowing to u16',ix([0,1,65000,65535],[65535,65536,65537,0xffffffff]),[(0,3)]*4)
