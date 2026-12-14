#version 460
layout(std140,binding=0) uniform Material {
    mat4 clip, directions, colours;
    vec4 params, fog, fogColour, lod, alpha, debug, bgFog;
} u;
layout(binding=0) uniform sampler2D image;
layout(location=0) out vec4 outputColour;
// v211 (Graphics > colour grading): fog.x on, fog.y saturation, fog.z contrast, fog.w warmth (red up, blue down),
// fogColour.w the S-curve's weight, fogColour.xyz a lift added to the shadows.
vec3 grade(vec3 c){
    if(u.fog.x>0.5){
        const float l=dot(c,vec3(0.299,0.587,0.114));
        c=mix(vec3(l),c,u.fog.y);
        c=clamp((c-0.5)*u.fog.z+0.5,0.0,1.0);
        c=mix(c,c*c*(3.0-2.0*c),u.fogColour.w);
        c=c*vec3(1.0+u.fog.w,1.0,1.0-u.fog.w)+u.fogColour.xyz*(1.0-c);
        c=clamp(c,0.0,1.0);
    }
    // v226 (Graphics > Contrast): lod.x = the black point lowered to 0 (negative: black lifted; white kept at 1),
    // lod.y = an S-curve's share (negative: flatter midtones)
    if(u.lod.x!=0.0){
        c=clamp((c-u.lod.x)/(1.0-u.lod.x),0.0,1.0);
        c=clamp(mix(c,c*c*(3.0-2.0*c),u.lod.y),0.0,1.0);
    }
    return c;
}
// v152: the scene's last pass onto the swapchain image (render.cpp postQuad), all optional:
// params.xy = 1 / the output's size (uv), bgFog.xy = 1 / the scene's size (texel steps).
// debug.x = FXAA (0 / 1), debug.y = sharpening (0..1, contrast-adaptive, limited to the neighbours'
// range: no halos), debug.z = upscaling (1 bicubic Catmull-Rom, 2 FSR 1 EASU), debug.w = debanding; bgFog.zw = the scene's size.
const vec3 Luma=vec3(0.299,0.587,0.114);
vec3 tap(vec2 uv){return textureLod(image,uv,0.0).rgb;}
vec3 fxaa(vec2 uv,vec2 px){
    const vec3 nw=tap(uv+vec2(-1.0,-1.0)*px),ne=tap(uv+vec2(1.0,-1.0)*px);
    const vec3 sw=tap(uv+vec2(-1.0,1.0)*px),se=tap(uv+vec2(1.0,1.0)*px),m=tap(uv);
    const float lnw=dot(nw,Luma),lne=dot(ne,Luma),lsw=dot(sw,Luma),lse=dot(se,Luma),lm=dot(m,Luma);
    const float lmin=min(lm,min(min(lnw,lne),min(lsw,lse))),lmax=max(lm,max(max(lnw,lne),max(lsw,lse)));
    if(lmax-lmin<max(0.0312,lmax*0.125))return m; // no edge: the pixel as drawn
    vec2 dir=vec2(-((lnw+lne)-(lsw+lse)),(lnw+lsw)-(lne+lse));
    const float reduce=max((lnw+lne+lsw+lse)*(0.25/8.0),1.0/128.0);
    dir=clamp(dir/(min(abs(dir.x),abs(dir.y))+reduce),vec2(-8.0),vec2(8.0))*px;
    const vec3 a=0.5*(tap(uv+dir*(1.0/3.0-0.5))+tap(uv+dir*(2.0/3.0-0.5)));
    const vec3 b=a*0.5+0.25*(tap(uv-dir*0.5)+tap(uv+dir*0.5));
    const float lb=dot(b,Luma);
    return (lb<lmin || lb>lmax)?a:b;
}
// Catmull-Rom from five bilinear taps (the weights of the middle two texels merged per axis).
vec3 bicubic(vec2 uv,vec2 size){
    const vec2 p=uv*size,tc=floor(p-0.5)+0.5,f=p-tc;
    const vec2 w0=f*(-0.5+f*(1.0-0.5*f)),w1=1.0+f*f*(-2.5+1.5*f),w2=f*(0.5+f*(2.0-1.5*f)),w3=f*f*(-0.5+0.5*f);
    const vec2 w12=w1+w2,t0=(tc-1.0)/size,t3=(tc+2.0)/size,t12=(tc+w2/w12)/size;
    const float a=w12.x*w0.y,b=w0.x*w12.y,c=w12.x*w12.y,d=w3.x*w12.y,e=w12.x*w3.y;
    const vec3 sum=tap(vec2(t12.x,t0.y))*a+tap(vec2(t0.x,t12.y))*b+tap(t12)*c+tap(vec2(t3.x,t12.y))*d+tap(vec2(t12.x,t3.y))*e;
    return clamp(sum/(a+b+c+d+e),0.0,1.0);
}
// v228 (FSR 1, renut's port): POST_FSR is this pass reading fsr_easu.frag's output-sized result at 1:1 (bgFog.xy = 1 /
// that target's size; the picture's texel = gl_FragCoord - params.zw) with FSR 1's RCAS as its sharpening: renut's
// fsr_rcas_ps.deko3d.glsl (renut_nx_ultimate_base, GPL-3.0; AMD's FsrRcasF, MIT), its five loads as bicubic()'s
// textureLod at texel centres; debug.y = RCAS's sharpness as a linear factor (exp2(-stops)), lod.z its flat threshold.
#ifdef POST_FSR
vec4 fsrAt(ivec2 p){return textureLod(image,(vec2(p)+0.5)*u.bgFog.xy,0.0);}
vec3 rcas(ivec2 sp){
    const vec3 b=fsrAt(sp+ivec2(0,-1)).rgb,d=fsrAt(sp+ivec2(-1,0)).rgb,e=fsrAt(sp).rgb,f=fsrAt(sp+ivec2(1,0)).rgb,h=fsrAt(sp+ivec2(0,1)).rgb;
    const float mnG=min(min(b.g,d.g),min(f.g,h.g)),mxG=max(max(b.g,d.g),max(f.g,h.g));
    if(u.debug.y<=0.0 || max(mxG,e.g)-min(mnG,e.g)<u.lod.z)return e;
    const vec3 mn4=vec3(min(min(b.r,d.r),min(f.r,h.r)),mnG,min(min(b.b,d.b),min(f.b,h.b)));
    const vec3 mx4=vec3(max(max(b.r,d.r),max(f.r,h.r)),mxG,max(max(b.b,d.b),max(f.b,h.b)));
    const vec3 hitMin=min(mn4,e)*(1.0/(4.0*mx4)),hitMax=(1.0-max(mx4,e))*(1.0/(4.0*mn4-4.0));
    const vec3 lobe3=max(-hitMin,hitMax);
    const float lobe=max(-0.1875,min(max(max(lobe3.r,lobe3.g),lobe3.b),0.0))*u.debug.y; // FSR_RCAS_LIMIT
    const float l4=4.0*lobe+1.0;
    float rcpL=uintBitsToFloat(0x7ef19fffu-floatBitsToUint(l4)); // AMD's APrxMedRcpF1
    rcpL=rcpL*(-rcpL*l4+2.0);
    return clamp((lobe*(b+d+h+f)+e)*rcpL,0.0,1.0);
}
#endif
float hash(vec2 p){return fract(sin(dot(p,vec2(12.9898,78.233)))*43758.5453);}
void main() {
    const vec2 uv=(gl_FragCoord.xy-u.params.zw)*u.params.xy,px=u.bgFog.xy;
#ifdef POST_FSR
    vec3 c=rcas(ivec2(gl_FragCoord.xy-u.params.zw)); // v228: EASU's result at 1:1, RCAS as the sharpening
#else
    vec3 c=u.debug.x>0.5?fxaa(uv,px):(u.debug.z>0.5?bicubic(uv,u.bgFog.zw):tap(uv));
#endif
#ifndef POST_FSR
    if(u.debug.y>0.0){
        const vec3 n=tap(uv+vec2(0.0,-1.0)*px),s=tap(uv+vec2(0.0,1.0)*px),e=tap(uv+vec2(1.0,0.0)*px),w=tap(uv+vec2(-1.0,0.0)*px);
        const vec3 lo=min(c,min(min(n,s),min(e,w))),hi=max(c,max(max(n,s),max(e,w)));
        // Weaker where the neighbourhood already has contrast (as AMD's CAS), clamped to it.
        const vec3 amp=sqrt(clamp(min(lo,1.0-hi)/max(hi,1e-4),0.0,1.0));
        const vec3 k=-amp*mix(0.125,0.2,u.debug.y);
        c=clamp((c+k*(n+s+e+w))/(1.0+4.0*k),lo,hi);
    }
#endif
    // Triangular noise of one 8-bit step: gradients (the sky, the fog) without visible bands.
    if(u.debug.w>0.5)c+=vec3((hash(gl_FragCoord.xy)+hash(gl_FragCoord.yx+17.0)-1.0)/255.0);
    outputColour=vec4(grade(c),1.0);
}
