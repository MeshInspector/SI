layout (early_fragment_tests) in;

struct Node
{
  uvec2 color; // packHalf2x16 of rg and ba
  float depth;
  uint next;
};

layout (binding=0, r32ui)      uniform uimage2D    heads;
layout (binding=0, offset=0) uniform atomic_uint numNodes;

layout (binding=0, std430) buffer Lists
{
  Node nodes [];
};

uniform mat4 model;
uniform mat4 view;
uniform mat4 proj;
uniform mat4 normal_matrix;

uniform highp usampler2D selection;// (in from base) selection BitSet
uniform highp usampler2D texturePerFace;      // (in from base) texture index for each face
uniform sampler2D faceNormals;     // (in from base) normals per face
uniform sampler2D faceColors;      // (in from base) face color
uniform bool perFaceColoring;      // (in from base) use faces colormap is true
uniform bool perVertColoring;      // (in from base) linear interpolate colors if true
uniform bool flatShading;          // (in from base) linear interpolate normals if false
uniform bool onlyOddFragments;     // (in from base) discard every second fragment
uniform bool useSampleMask;        // (in from base) target is multisampled, else gl_SampleMask is ignored
uniform bool showSelFaces;         // (in from base) use selection or not

uniform vec4 mainColor;            // (in from base) main color
uniform vec4 selectionColor;       // (in from base) selection color
uniform vec4 backColor;            // (in from base) back face color
uniform vec4 selBackColor;         // (in from base) selection back face color
uniform bool useClippingPlane;     // (in from base) clip primitive by plane if true
uniform vec4 clippingPlane;        // (in from base) clipping plane
uniform bool mirrored;
uniform highp sampler2DArray tex;  // (in from base) texture
uniform float specExp;             // (in from base) lighting parameter 
uniform bool useTexture;           // (in from base) enable texture
uniform vec3 ligthPosEye;          // (in from base) light position transformed by view only (not proj)
                                     
uniform float ambientStrength;     // (in from base) non-directional lighting
uniform float material_diffuse;    // (in from base) material diffuse
uniform float specularStrength;    // (in from base) reflection intensity
uniform float globalAlpha;         // (in from base) global transparency multiplier
uniform float gamma;               // (in from base) gamma correction

uniform sampler2D envMap;          // (in from base) environment map
uniform float envMapCoeff;         // (in from base) environment map coeff
uniform vec4 glowColor;            // (in from base) rim highlight, rgb with its intensity in alpha; 0 alpha = no glow
uniform float glowWidth;           // (in from base) rim highlight thickness as a share of the silhouette
uniform float greyAmount;          // (in from base) desaturation, 0 keeps the colour, 1 is fully grey
                                    
in vec3 position_eye;              // (in from vertex shader) vert position transformed by model and view (not proj)
in vec3 normal_eye;                // (in from vertex shader) vert normal transformed by model and view (not proj)
in vec4 Ki;                        // (in from vertex shader) vert color
in vec2 texcoordi;                 // (in from vertex shader) vert uv coordinate
in vec3 world_pos;                 // (in from vertex shader) vert transformed position
  
in float primitiveIdf0;
in float primitiveIdf1;
                                     
out vec4 outColor;                 // (out to render) fragment color

void main()
{
    if (useClippingPlane && dot(world_pos,vec3(clippingPlane))>clippingPlane.w)
        discard;

    gl_SampleMask[0] = gl_SampleMaskIn[0];
    if ( onlyOddFragments )
    {
        if ( !useSampleMask )
        {
            if ( ( ( int( gl_FragCoord.x ) + int( gl_FragCoord.y ) ) % 2 ) == 1 )
                discard;
        }
        else
        {
            if (mod(gl_FragCoord.x + gl_FragCoord.y, 2) < 1)
                gl_SampleMask[0] = gl_SampleMaskIn[0] & 0xaaaaaaaa;
            else
                gl_SampleMask[0] = gl_SampleMaskIn[0] & 0x55555555;
        }
    }
//#ifdef __EMSCRIPTEN__
//    uint primitiveId = ( uint(primitiveIdf1) << 20u ) + uint(primitiveIdf0);
//#endif
    uint primitiveId = uint(gl_PrimitiveID);

    vec3 normEyeCpy = normal_eye;
    if (flatShading)
    {
        ivec2 texSize = textureSize(faceNormals, 0);
        vec3 norm = vec3(texelFetch(faceNormals, ivec2(primitiveId % uint(texSize.x), primitiveId / uint(texSize.x)), 0));
        normEyeCpy = vec3 (normal_matrix * vec4 (norm, 0.0));
    }
    
    normEyeCpy = normalize( normEyeCpy ); // once: every use below needs it unit-length
    vec3 vector_to_light_eye = ligthPosEye - position_eye;
    vec3 direction_to_light_eye = normalize (vector_to_light_eye);
    float dot_prod = dot(direction_to_light_eye, normEyeCpy);
      
    vec4 colorCpy;
    bool selected = false;
    if (showSelFaces)
    {
        ivec2 texSize = textureSize(selection, 0);
        uint index = primitiveId / 32u;
        uint block = texelFetch(selection, ivec2(index % uint(texSize.x), index / uint(texSize.x)), 0).r;
        selected = bool(block & uint(1 << (primitiveId % 32u)));
    }
    if (mirrored)
        dot_prod = -dot_prod;

    if (gl_FrontFacing == mirrored)
        if (!selected)
            colorCpy = backColor;
        else
            colorCpy = selBackColor;
    else
        if (selected)
            colorCpy = selectionColor;
        else
            if (perFaceColoring)
            {
                ivec2 texSize = textureSize(faceColors, 0);
                colorCpy = texelFetch(faceColors, ivec2(primitiveId % uint(texSize.x), primitiveId / uint(texSize.x)), 0);
            }
            else 
            if (perVertColoring)
                colorCpy = Ki;
            else
                colorCpy = mainColor;

    if (useTexture && !selected)
    {
        ivec2 tPFTexSize = textureSize( texturePerFace, 0 );
        vec4 textColor;
        if(tPFTexSize.x == 0)
          textColor = texture(tex, vec3(texcoordi, 0.0));
        else
        {
          uint textId = texelFetch(texturePerFace, ivec2( primitiveId % uint(tPFTexSize.x), primitiveId / uint(tPFTexSize.x) ), 0 ).r;
          textColor = texture(tex, vec3(texcoordi, float(textId)));
        }
        float destA = colorCpy.a;
        colorCpy.a = textColor.a + destA * (1.0 - textColor.a);
        if (colorCpy.a == 0.0)
            colorCpy.rgb = vec3(0);
        else
            colorCpy.rgb = mix(colorCpy.rgb*destA,textColor.rgb,textColor.a)/colorCpy.a;
    }  

    if (gl_FrontFacing == false) // don't use !gl_FrontFacing for some rare mac issue
        dot_prod = -dot_prod;

    dot_prod = max(dot_prod,0.0);

    vec3 reflection_eye = reflect (-direction_to_light_eye, normEyeCpy);
    vec3 surface_to_viewer_eye = normalize (-position_eye);
    float dot_prod_specular = dot (reflection_eye, surface_to_viewer_eye);
    dot_prod_specular = max(dot_prod_specular,0);
    float specular_factor = pow (dot_prod_specular, specExp);

    vec3 ligthColor = vec3(1.0,1.0,1.0);
    vec3 color = vec3(colorCpy);

    // environment map
    float envCoeff = 0.;
    vec3 base = vec3(0);
    if (envMapCoeff > 0.)
    {
        envCoeff = envMapCoeff;
        vec3 r = reflect(-surface_to_viewer_eye, normEyeCpy);
        vec2 vN = vec2(0);

        // Blinn/Newell Latitude Mapping
        {
            float PI_F = 3.14159265358979f;
            float x = r.z; // direction of camera (0,0,-1)
            float y = r.x; // direction of camera (0,0,-1)
            float z = r.y;
            vN.x = atan(y / x);
            if (y < 0. && x < 0.)
                vN.x = vN.x - PI_F;
            else if (y > 0. && x < 0.)
                vN.x = vN.x + PI_F;

            vN.x = (PI_F - vN.x) / (2.0 * PI_F);
            vN.y = acos(-z) / PI_F;
        }
// OpenGL Spherical Mapping
//      {
//            float m = 2. * sqrt(
//                pow(r.x, 2.) +
//                pow(r.y, 2.) +
//                pow(r.z + 1., 2.));
//            vN = r.xy / m + .5;
//      }
        base = texture(envMap, vec2(vN.x, vN.y)).rgb;
    }

    vec3 ambient = ambientStrength * ligthColor;
    vec3 diffuse = material_diffuse * (dot_prod * ligthColor);
    vec3 specular = specular_factor * specularStrength * ligthColor;
    
    vec3 res = (ambient + diffuse + specular) * color;
    res = pow(res, vec3(1.0/gamma)); 
    if (envCoeff > 0.)
    {
        // various methods for mix coeff
//      res = res + base * pow (1. - max(dot (surface_to_viewer_eye, normalize(normEyeCpy)), 0.), envCoeff);
//      res = res + base * envCoeff;
        res = mix(res,base,envCoeff);
    }

    if ( greyAmount > 0.0 )
        res = mix( res, vec3( dot( res, vec3( 0.299, 0.587, 0.114 ) ) ), greyAmount );

    // rim highlight, after gamma so the configured colour reaches the screen as is
    if ( glowColor.a > 0.0 )
    {
        float rim = 1.0 - abs( dot( normEyeCpy, surface_to_viewer_eye ) );
        res = mix( res, glowColor.rgb, smoothstep( 1.0 - glowWidth, 1.0, rim ) * glowColor.a );
    }

    outColor = vec4(res,colorCpy.a*globalAlpha);

    if (outColor.a == 0.0)
        discard;

    uint nodeIndex = atomicCounterIncrement(numNodes);
    
    // is there any space ?
    if (nodeIndex < uint(nodes.length()))
    {
        uint prev = imageAtomicExchange(heads, ivec2(gl_FragCoord.xy), nodeIndex);

        nodes [nodeIndex].color = uvec2(packHalf2x16(outColor.rg), packHalf2x16(outColor.ba));
        nodes [nodeIndex].depth = gl_FragCoord.z;
        nodes [nodeIndex].next  = prev;
    }
    discard;
}