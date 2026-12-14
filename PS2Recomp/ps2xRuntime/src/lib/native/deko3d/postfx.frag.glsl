#version 460
// v164: post.frag.glsl specialised for FXAA (debug.x on): the same code without the bicubic path.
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
// range: no halos), debug.z = bicubic (Catmull-Rom) upscaling, debug.w = debanding; bgFog.zw = the scene's size.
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
float hash(vec2 p){return fract(sin(dot(p,vec2(12.9898,78.233)))*43758.5453);}
void main() {
    const vec2 uv=(gl_FragCoord.xy-u.params.zw)*u.params.xy,px=u.bgFog.xy;
    vec3 c=fxaa(uv,px); // v164: post.frag.glsl with FXAA on (render.cpp postQuad picks it then), no bicubic code
    if(u.debug.y>0.0){
        const vec3 n=tap(uv+vec2(0.0,-1.0)*px),s=tap(uv+vec2(0.0,1.0)*px),e=tap(uv+vec2(1.0,0.0)*px),w=tap(uv+vec2(-1.0,0.0)*px);
        const vec3 lo=min(c,min(min(n,s),min(e,w))),hi=max(c,max(max(n,s),max(e,w)));
        // Weaker where the neighbourhood already has contrast (as AMD's CAS), clamped to it.
        const vec3 amp=sqrt(clamp(min(lo,1.0-hi)/max(hi,1e-4),0.0,1.0));
        const vec3 k=-amp*mix(0.125,0.2,u.debug.y);
        c=clamp((c+k*(n+s+e+w))/(1.0+4.0*k),lo,hi);
    }
    // Triangular noise of one 8-bit step: gradients (the sky, the fog) without visible bands.
    if(u.debug.w>0.5)c+=vec3((hash(gl_FragCoord.xy)+hash(gl_FragCoord.yx+17.0)-1.0)/255.0);
    outputColour=vec4(grade(c),1.0);
}
