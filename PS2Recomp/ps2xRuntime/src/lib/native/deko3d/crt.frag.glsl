#version 460
// v195 (the user's request): a CRT television look as the scene's last pass (render.cpp postQuad picks it in
// place of post/postfx/postplain when the menu's CRT filter is on). Output pixel space:
// params.xy = 1 / the output's size; debug.x = beam width at black (scanline units), debug.y = scanlines on the
// screen, debug.z = curvature, debug.w = phosphor mask depth (0 none .. 1 black); bgFog.x = brightness gain,
// bgFog.y = beam width added at white, bgFog.zw = the output's size.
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
const vec3 Luma=vec3(0.299,0.587,0.114);
// A little horizontal softness, as an analogue signal: two taps half an output pixel apart.
vec3 line(float x,float y){
    const float dx=0.5*u.params.x;
    const vec3 a=textureLod(image,vec2(x-dx,y),0.0).rgb,b=textureLod(image,vec2(x+dx,y),0.0).rgb;
    const vec3 c=0.5*(a+b);
    return c*c; // roughly linear light: the beams add up as light does
}
// The beam's brightness at a distance d (scanline units) from its centre; bright lines are wider.
vec3 beam(float d,vec3 c){
    const vec3 w=u.debug.x+u.bgFog.y*sqrt(c);
    return exp(-0.5*d*d/(w*w));
}
void main(){
    vec2 uv=(gl_FragCoord.xy-u.params.zw)*u.params.xy; // v209: params.zw the picture's corner (4:3 bars)
    // Barrel curvature around the centre, and the screen's rounded dark edge.
    const vec2 cc=uv-0.5;
    uv=0.5+cc*(1.0+u.debug.z*dot(cc,cc))*(1.0-0.25*u.debug.z);
    const vec2 edge=smoothstep(vec2(0.0),vec2(0.004+u.debug.z*0.05),uv)*smoothstep(vec2(0.0),vec2(0.004+u.debug.z*0.05),1.0-uv);
    if(uv.x<0.0 || uv.y<0.0 || uv.x>1.0 || uv.y>1.0){outputColour=vec4(0.0,0.0,0.0,1.0);return;}
    // The two scanlines around this pixel, each read along its centre.
    const float lines=u.debug.y,y=uv.y*lines-0.5,yi=floor(y),f=y-yi;
    const vec3 a=line(uv.x,(yi+0.5)/lines),b=line(uv.x,(yi+1.5)/lines);
    vec3 c=a*beam(f,a)+b*beam(1.0-f,b);
    // Aperture grille: each output column lets one phosphor colour through more than the others.
    const int column=int(gl_FragCoord.x)%3;
    const vec3 phosphor=vec3(column==0?1.0:0.0,column==1?1.0:0.0,column==2?1.0:0.0);
    c*=mix(vec3(1.0-u.debug.w),vec3(1.0),phosphor);
    c*=u.bgFog.x;
    // Soft vignette, as the tube's corners.
    c*=mix(1.0,0.82,smoothstep(0.15,0.55,dot(cc,cc)*1.6))*edge.x*edge.y;
    outputColour=vec4(grade(sqrt(max(c,vec3(0.0)))),1.0);
}
