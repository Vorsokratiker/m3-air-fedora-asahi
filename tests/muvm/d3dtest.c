/* d3dtest [FRAMES]: Direct3D 11: compute, an indexed textured draw with depth
 * and blending into a texture, read back and checked; then FRAMES in a window. */
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <math.h>
#define CK(x) do{HRESULT h=(x);if(FAILED(h)){printf("FAIL %s: %08lx (line %d)\n",#x,h,__LINE__);return 1;}}while(0)
static const char hlsl[]=
"cbuffer C:register(b0){float4 off;float4 tint;};Texture2D t:register(t0);SamplerState s:register(s0);"
"struct V{float4 p:SV_Position;float2 uv:TEXCOORD0;};"
"V vs(float3 p:POSITION,float2 uv:TEXCOORD){V o;o.p=float4(p+off.xyz,1);o.uv=uv;return o;}"
"float4 ps(V v):SV_Target{return t.Sample(s,v.uv)*tint;}"
"RWStructuredBuffer<uint> u:register(u0);[numthreads(64,1,1)]void cs(uint3 i:SV_DispatchThreadID){u[i.x]=i.x*i.x+7;}";
static LRESULT CALLBACK wp(HWND h,UINT m,WPARAM w,LPARAM l){return DefWindowProcA(h,m,w,l);}
static ID3DBlob*comp(const char*e,const char*t){ID3DBlob*b=0,*er=0;if(FAILED(D3DCompile(hlsl,sizeof hlsl-1,0,0,0,e,t,0,0,&b,&er)))printf("compile %s: %s\n",e,er?(char*)ID3D10Blob_GetBufferPointer(er):"?");return b;}
int main(int argc,char**argv){
 setvbuf(stdout,0,_IONBF,0);int frames=argc>1?atoi(argv[1]):0;
 WNDCLASSA wc={.lpfnWndProc=wp,.hInstance=GetModuleHandleA(0),.lpszClassName="d3dtest"};RegisterClassA(&wc);
 HWND w=CreateWindowA("d3dtest","d3dtest",WS_POPUP|WS_VISIBLE,100,100,640,480,0,0,wc.hInstance,0);
 DXGI_SWAP_CHAIN_DESC sd={.BufferDesc={.Width=640,.Height=480,.Format=DXGI_FORMAT_R8G8B8A8_UNORM},.SampleDesc={1,0},.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT,.BufferCount=2,.OutputWindow=w,.Windowed=TRUE,.SwapEffect=DXGI_SWAP_EFFECT_FLIP_DISCARD};
 ID3D11Device*d;ID3D11DeviceContext*c;IDXGISwapChain*sc;D3D_FEATURE_LEVEL fl,want[]={D3D_FEATURE_LEVEL_11_1,D3D_FEATURE_LEVEL_11_0};
 CK(D3D11CreateDeviceAndSwapChain(0,D3D_DRIVER_TYPE_HARDWARE,0,0,want,2,D3D11_SDK_VERSION,&sd,&sc,&d,&fl,&c));
 IDXGIDevice*xd;IDXGIAdapter*ad;DXGI_ADAPTER_DESC de;CK(ID3D11Device_QueryInterface(d,&IID_IDXGIDevice,(void**)&xd));CK(IDXGIDevice_GetAdapter(xd,&ad));IDXGIAdapter_GetDesc(ad,&de);
 printf("adapter %ls, feature level %x, %u MiB\n",de.Description,fl,(unsigned)(de.DedicatedVideoMemory>>20));
 int bad=0;
 {ID3DBlob*b=comp("cs","cs_5_0");if(!b)return 1;ID3D11ComputeShader*cs;CK(ID3D11Device_CreateComputeShader(d,ID3D10Blob_GetBufferPointer(b),ID3D10Blob_GetBufferSize(b),0,&cs));
 D3D11_BUFFER_DESC bd={4096,D3D11_USAGE_DEFAULT,D3D11_BIND_UNORDERED_ACCESS,0,D3D11_RESOURCE_MISC_BUFFER_STRUCTURED,4};ID3D11Buffer*u,*r;CK(ID3D11Device_CreateBuffer(d,&bd,0,&u));
 bd=(D3D11_BUFFER_DESC){4096,D3D11_USAGE_STAGING,0,D3D11_CPU_ACCESS_READ};CK(ID3D11Device_CreateBuffer(d,&bd,0,&r));ID3D11UnorderedAccessView*v;CK(ID3D11Device_CreateUnorderedAccessView(d,(void*)u,0,&v));
 ID3D11DeviceContext_CSSetShader(c,cs,0,0);ID3D11DeviceContext_CSSetUnorderedAccessViews(c,0,1,&v,0);ID3D11DeviceContext_Dispatch(c,16,1,1);ID3D11DeviceContext_CopyResource(c,(void*)r,(void*)u);
 D3D11_MAPPED_SUBRESOURCE m;CK(ID3D11DeviceContext_Map(c,(void*)r,0,D3D11_MAP_READ,0,&m));int e=0;for(unsigned i=0;i<1024;i++)e+=((UINT*)m.pData)[i]!=i*i+7;ID3D11DeviceContext_Unmap(c,(void*)r,0);printf("compute: %d wrong\n",e);bad+=e;}
 ID3DBlob*vb=comp("vs","vs_5_0"),*pb=comp("ps","ps_5_0");if(!vb||!pb)return 1;ID3D11VertexShader*vs;ID3D11PixelShader*ps;
 CK(ID3D11Device_CreateVertexShader(d,ID3D10Blob_GetBufferPointer(vb),ID3D10Blob_GetBufferSize(vb),0,&vs));CK(ID3D11Device_CreatePixelShader(d,ID3D10Blob_GetBufferPointer(pb),ID3D10Blob_GetBufferSize(pb),0,&ps));
 D3D11_INPUT_ELEMENT_DESC ie[]={{"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0},{"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,12}};ID3D11InputLayout*il;CK(ID3D11Device_CreateInputLayout(d,ie,2,ID3D10Blob_GetBufferPointer(vb),ID3D10Blob_GetBufferSize(vb),&il));
 float q[]={-.5,.5,.5,0,0, .5,.5,.5,1,0, -.5,-.5,.5,0,1, .5,-.5,.5,1,1};WORD ix[]={0,1,2,2,1,3};D3D11_BUFFER_DESC bd={sizeof q,D3D11_USAGE_IMMUTABLE,D3D11_BIND_VERTEX_BUFFER};D3D11_SUBRESOURCE_DATA in={q};ID3D11Buffer*vbuf,*ibuf,*cb;CK(ID3D11Device_CreateBuffer(d,&bd,&in,&vbuf));
 bd=(D3D11_BUFFER_DESC){sizeof ix,D3D11_USAGE_IMMUTABLE,D3D11_BIND_INDEX_BUFFER};in.pSysMem=ix;CK(ID3D11Device_CreateBuffer(d,&bd,&in,&ibuf));bd=(D3D11_BUFFER_DESC){32,D3D11_USAGE_DYNAMIC,D3D11_BIND_CONSTANT_BUFFER,D3D11_CPU_ACCESS_WRITE};CK(ID3D11Device_CreateBuffer(d,&bd,0,&cb));
 UINT tx[4]={0xff0000ff,0xff00ff00,0xffff0000,0xffffffff};D3D11_TEXTURE2D_DESC td={2,2,1,1,DXGI_FORMAT_R8G8B8A8_UNORM,{1,0},D3D11_USAGE_IMMUTABLE,D3D11_BIND_SHADER_RESOURCE};in=(D3D11_SUBRESOURCE_DATA){tx,8};ID3D11Texture2D*tex,*rt,*st,*dt,*bb;ID3D11ShaderResourceView*srv;CK(ID3D11Device_CreateTexture2D(d,&td,&in,&tex));CK(ID3D11Device_CreateShaderResourceView(d,(void*)tex,0,&srv));
 D3D11_SAMPLER_DESC sa={D3D11_FILTER_MIN_MAG_MIP_POINT,3,3,3,0,1,D3D11_COMPARISON_NEVER,{0},0,1};ID3D11SamplerState*ss;CK(ID3D11Device_CreateSamplerState(d,&sa,&ss));
 td=(D3D11_TEXTURE2D_DESC){640,480,1,1,DXGI_FORMAT_R8G8B8A8_UNORM,{1,0},0,D3D11_BIND_RENDER_TARGET};CK(ID3D11Device_CreateTexture2D(d,&td,0,&rt));td.Usage=D3D11_USAGE_STAGING;td.BindFlags=0;td.CPUAccessFlags=D3D11_CPU_ACCESS_READ;CK(ID3D11Device_CreateTexture2D(d,&td,0,&st));
 td=(D3D11_TEXTURE2D_DESC){640,480,1,1,DXGI_FORMAT_D24_UNORM_S8_UINT,{1,0},0,D3D11_BIND_DEPTH_STENCIL};CK(ID3D11Device_CreateTexture2D(d,&td,0,&dt));ID3D11RenderTargetView*rv,*bv;ID3D11DepthStencilView*dv;CK(ID3D11Device_CreateRenderTargetView(d,(void*)rt,0,&rv));CK(ID3D11Device_CreateDepthStencilView(d,(void*)dt,0,&dv));
 CK(IDXGISwapChain_GetBuffer(sc,0,&IID_ID3D11Texture2D,(void**)&bb));CK(ID3D11Device_CreateRenderTargetView(d,(void*)bb,0,&bv));
 D3D11_BLEND_DESC bl={0};bl.RenderTarget[0]=(D3D11_RENDER_TARGET_BLEND_DESC){TRUE,D3D11_BLEND_ONE,D3D11_BLEND_ONE,D3D11_BLEND_OP_ADD,D3D11_BLEND_ONE,D3D11_BLEND_ZERO,D3D11_BLEND_OP_ADD,15};ID3D11BlendState*bs;CK(ID3D11Device_CreateBlendState(d,&bl,&bs));
 D3D11_VIEWPORT vp={0,0,640,480,0,1};UINT str=20,z=0;LARGE_INTEGER f,t0,t1;QueryPerformanceFrequency(&f);QueryPerformanceCounter(&t0);
 for(int n=0;n<=frames;n++){ID3D11RenderTargetView*v=n?bv:rv;float bg[]={0,0,.2,1};
  ID3D11DeviceContext_OMSetRenderTargets(c,1,&v,dv);ID3D11DeviceContext_ClearRenderTargetView(c,v,bg);ID3D11DeviceContext_ClearDepthStencilView(c,dv,3,1,0);
  ID3D11DeviceContext_IASetInputLayout(c,il);ID3D11DeviceContext_IASetVertexBuffers(c,0,1,&vbuf,&str,&z);ID3D11DeviceContext_IASetIndexBuffer(c,ibuf,DXGI_FORMAT_R16_UINT,0);ID3D11DeviceContext_IASetPrimitiveTopology(c,D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  ID3D11DeviceContext_VSSetShader(c,vs,0,0);ID3D11DeviceContext_PSSetShader(c,ps,0,0);ID3D11DeviceContext_VSSetConstantBuffers(c,0,1,&cb);ID3D11DeviceContext_PSSetConstantBuffers(c,0,1,&cb);ID3D11DeviceContext_PSSetShaderResources(c,0,1,&srv);ID3D11DeviceContext_PSSetSamplers(c,0,1,&ss);ID3D11DeviceContext_RSSetViewports(c,1,&vp);ID3D11DeviceContext_OMSetBlendState(c,bs,0,~0u);
  for(int k=0;k<2;k++){ /* the second quad is behind the first: depth must hide it */
   D3D11_MAPPED_SUBRESOURCE m;CK(ID3D11DeviceContext_Map(c,(void*)cb,0,D3D11_MAP_WRITE_DISCARD,0,&m));float a=n*.02f,o[8]={n?.3f*sinf(a):0,n?.3f*cosf(a):0,k*.2f,0,1,1,1,1};memcpy(m.pData,o,32);ID3D11DeviceContext_Unmap(c,(void*)cb,0);ID3D11DeviceContext_DrawIndexed(c,6,0,0);}
  if(!n){ID3D11DeviceContext_CopyResource(c,(void*)st,(void*)rt);D3D11_MAPPED_SUBRESOURCE m;CK(ID3D11DeviceContext_Map(c,(void*)st,0,D3D11_MAP_READ,0,&m));
   struct{int x,y;UINT v;}p[]={{10,10,0xff330000},{200,150,0xff3300ff},{440,150,0xff33ff00},{200,330,0xffff0000},{440,330,0xffffffff}};
   for(int i=0;i<5;i++){UINT g=*(UINT*)((char*)m.pData+p[i].y*m.RowPitch+p[i].x*4);if(g!=p[i].v){printf("pixel %d,%d: %08x, not %08x\n",p[i].x,p[i].y,g,p[i].v);bad++;}}
   ID3D11DeviceContext_Unmap(c,(void*)st,0);printf("draw: checked\n");QueryPerformanceCounter(&t0);}
  else{CK(IDXGISwapChain_Present(sc,0,0));MSG g;while(PeekMessageA(&g,0,0,0,PM_REMOVE))DispatchMessageA(&g);}}
 QueryPerformanceCounter(&t1);if(frames)printf("%d frames, %.0f fps\n",frames,frames*(double)f.QuadPart/(t1.QuadPart-t0.QuadPart));
 puts(bad?"FAIL d3dtest":"PASS d3dtest");return bad!=0;}
