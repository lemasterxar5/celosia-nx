#version 460
// v164: post.frag.glsl with no option on (no FXAA, sharpening, bicubic or debanding: the frame generation's
// input, MSAA alone): the same one tap and alpha 1, without the other paths. render.cpp postQuad picks it then.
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
void main(){outputColour=vec4(grade(textureLod(image,(gl_FragCoord.xy-u.params.zw)*u.params.xy,0.0).rgb),1.0);}
