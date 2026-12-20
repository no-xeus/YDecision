"""Optional Linux software parity runner. Use the same GLSL body and probe layout as Vulkan."""
import ctypes as c
import os
from pathlib import Path
import sys
import numpy as np
root=Path(__file__).resolve().parents[1]
src=(root/'shaders/terrain_bake.comp').read_text().replace('#include "terrain_bake.glsl"',(root/'shaders/terrain_bake.glsl').read_text())
P,I,U,S,Z,B=c.c_void_p,c.c_int,c.c_uint,c.c_char_p,c.c_size_t,c.c_bool
def bind(lib,name,result,*args):
    f=getattr(lib,name)
    f.restype=result
    f.argtypes=args
    return f
sc=c.CDLL('libshaderc.so.1')
def shader(name,*args):
    return bind(sc,'shaderc_'+name,*args)
compiler=shader('compiler_initialize',P)()
options=shader('compile_options_initialize',P)()
shader('compile_options_set_target_env',None,P,I,U)(options,0,(1<<22)|(3<<12))
shader('compile_options_set_optimization_level',None,P,I)(options,2)
raw=src.encode()
result=shader('compile_into_spv',P,P,S,Z,I,S,S,P)(compiler,raw,len(raw),2,b'terrain_bake.comp',b'main',options)
if shader('result_get_compilation_status',I,P)(result):
    raise RuntimeError(shader('result_get_error_message',S,P)(result))
print('Vulkan 1.3 SPIR-V bytes',shader('result_get_length',Z,P)(result))
shader('result_release',None,P)(result)
shader('compile_options_release',None,P)(options)
shader('compiler_release',None,P)(compiler)
os.environ['EGL_PLATFORM']='surfaceless'
os.environ['LIBGL_ALWAYS_SOFTWARE']='1'
egl=c.CDLL('libEGL.so.1')
gl=c.CDLL('libGL.so.1')
def e(name,*args): return bind(egl,'egl'+name,*args)
def g(name,*args): return bind(gl,'gl'+name,*args)
def need(ok):
    if not ok: raise RuntimeError('EGL setup failed: '+hex(e('GetError',I)()))
d=e('GetDisplay',P,P)(None)
need(e('Initialize',U,P,P,P)(d,None,None))
need(e('BindAPI',U,U)(0x30a2))
attrs=(I*5)(0x3098,4,0x30fb,5,0x3038)
ctx=e('CreateContext',P,P,P,P,P)(d,None,None,attrs)
need(ctx)
need(e('MakeCurrent',U,P,P,P,P)(d,None,None,ctx))
print('GL',g('GetString',S,U)(0x1f01).decode())
src=src.replace('#version 460','#version 450').replace('#extension GL_GOOGLE_include_directive : require','')
s=g('CreateShader',U,U)(0x91b9)
g('ShaderSource',None,U,I,P,P)(s,1,c.byref(S(src.encode())),None)
g('CompileShader',None,U)(s)
def status(kind,obj,token):
    ok=I()
    g('Get'+kind+'iv',None,U,U,P)(obj,token,c.byref(ok))
    if not ok.value:
        log=c.create_string_buffer(8192)
        g('Get'+kind+'InfoLog',None,U,I,P,P)(obj,len(log),None,log)
        raise RuntimeError(log.value.decode())
status('Shader',s,0x8b81)
prog=g('CreateProgram',U)()
g('AttachShader',None,U,U)(prog,s)
g('LinkProgram',None,U)(prog)
status('Program',prog,0x8b82)
g('UseProgram',None,U)(prog)
buf=U()
g('GenBuffers',None,I,P)(1,c.byref(buf))
target=0x90d2
g('BindBuffer',None,U,U)(target,buf)
data=np.fromfile(sys.argv[1],dtype='<f4')
n,m=map(int,data[:2])
offset=24+6*(n+2)**2+m*m*(2 if data[20]>0 else 1)
samples=data[offset:].reshape(47104,8)
print('face side',n,'tile side',m,'buffer bytes',data.nbytes)
g('BufferData',None,U,Z,P,U)(target,data.nbytes,data.ctypes.data,0x88e8)
g('BindBufferBase',None,U,U,U)(target,0,buf)
g('DispatchCompute',None,U,U,U)(len(samples)//64,1,1)
g('MemoryBarrier',None,U)(0x200)
g('GetBufferSubData',None,U,Z,Z,P)(target,0,data.nbytes,data.ctypes.data)
err=g('GetError',U)()
if err: raise RuntimeError(hex(err))
errors=np.abs(samples[:,3].astype(float)-samples[:,7])
start=0
for label,end in zip(['global','edges','interior','boundary'],[20480,26624,43008,47104]):
    part=errors[start:end]
    print(label,len(part),'mean/p99/max metres',part.mean(),np.percentile(part,99),part.max())
    start=end
if not np.all(errors<=.2): raise RuntimeError('height tolerance exceeded')
e('MakeCurrent',U,P,P,P,P)(d,None,None,None)
e('DestroyContext',U,P,P)(d,ctx)
e('Terminate',U,P)(d)
