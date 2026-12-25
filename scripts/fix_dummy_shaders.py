import os, re, sys

ASSETS_DIR = sys.argv[1] if len(sys.argv) > 1 else "ExportedProject/Assets"

def extract_properties(txt):
    m = re.search(r'\bProperties\s*\{', txt)
    if not m:
        return 'Properties {\n    _MainTex ("Base (RGB)", 2D) = "white" {}\n}'
    start = m.start()
    i = txt.find('{', start)
    depth = 0
    while i < len(txt):
        if txt[i] == '{':
            depth += 1
        elif txt[i] == '}':
            depth -= 1
            if depth == 0:
                return txt[start:i + 1]
        i += 1
    return 'Properties {\n    _MainTex ("Base (RGB)", 2D) = "white" {}\n}'

def ensure_prop(props, name, decl):
    if re.search(r'\b' + re.escape(name) + r'\b', props):
        return props
    idx = props.rfind('}')
    return props[:idx] + f'    {decl}\n' + props[idx:]

def has_prop(props, name):
    return bool(re.search(r'\b' + re.escape(name) + r'\b', props))

def make_ngui_font(name, props):
    props = ensure_prop(props, "_MainTex", '_MainTex ("Font Texture", 2D) = "white" {}')
    return f'''Shader "{name}" {{
{props}
SubShader {{
    LOD 200
    Tags {{ "Queue"="Transparent" "IgnoreProjector"="True" "RenderType"="Transparent" }}
    Pass {{
        Cull Off
        Lighting Off
        ZWrite Off
        Offset -1, -1
        Blend SrcAlpha OneMinusSrcAlpha
        CGPROGRAM
        #pragma vertex vert
        #pragma fragment frag
        #include "UnityCG.cginc"
        sampler2D _MainTex;
        float4 _MainTex_ST;
        struct appdata_t {{ float4 vertex : POSITION; half4 color : COLOR; float2 uv : TEXCOORD0; }};
        struct v2f {{ float4 pos : SV_POSITION; half4 color : COLOR; float2 uv : TEXCOORD0; }};
        v2f vert(appdata_t v) {{
            v2f o;
            o.pos = UnityObjectToClipPos(v.vertex);
            o.color = v.color;
            o.uv = TRANSFORM_TEX(v.uv, _MainTex);
            return o;
        }}
        fixed4 frag(v2f i) : SV_Target {{
            fixed4 c = i.color;
            c.a *= tex2D(_MainTex, i.uv).a;
            return c;
        }}
        ENDCG
    }}
}}
Fallback Off
}}
'''

def make_ngui_unlit(name, props, blend="SrcAlpha OneMinusSrcAlpha", masked=False):
    props = ensure_prop(props, "_MainTex", '_MainTex ("Base (RGB), Alpha (A)", 2D) = "white" {}')
    use_mask = masked and has_prop(props, "_Mask")
    mask_decl = "sampler2D _Mask;" if use_mask else ""
    mask_line = "c.a *= tex2D(_Mask, i.uv).a;" if use_mask else ""
    return f'''Shader "{name}" {{
{props}
SubShader {{
    LOD 200
    Tags {{ "Queue"="Transparent" "IgnoreProjector"="True" "RenderType"="Transparent" }}
    Pass {{
        Cull Off
        Lighting Off
        ZWrite Off
        Offset -1, -1
        Blend {blend}
        CGPROGRAM
        #pragma vertex vert
        #pragma fragment frag
        #include "UnityCG.cginc"
        sampler2D _MainTex;
        float4 _MainTex_ST;
        {mask_decl}
        struct appdata_t {{ float4 vertex : POSITION; half4 color : COLOR; float2 uv : TEXCOORD0; }};
        struct v2f {{ float4 pos : SV_POSITION; half4 color : COLOR; float2 uv : TEXCOORD0; }};
        v2f vert(appdata_t v) {{
            v2f o;
            o.pos = UnityObjectToClipPos(v.vertex);
            o.color = v.color;
            o.uv = TRANSFORM_TEX(v.uv, _MainTex);
            return o;
        }}
        fixed4 frag(v2f i) : SV_Target {{
            fixed4 c = tex2D(_MainTex, i.uv) * i.color;
            {mask_line}
            return c;
        }}
        ENDCG
    }}
}}
Fallback Off
}}
'''

def make_depth(name, props):
    return f'''Shader "{name}" {{
{props}
SubShader {{
    Tags {{ "Queue"="Geometry-10" "RenderType"="Opaque" }}
    Pass {{
        ColorMask 0
        ZWrite On
        Cull Off
        CGPROGRAM
        #pragma vertex vert
        #pragma fragment frag
        #include "UnityCG.cginc"
        float4 vert(float4 v : POSITION) : SV_POSITION {{ return UnityObjectToClipPos(v); }}
        fixed4 frag() : SV_Target {{ return fixed4(0,0,0,0); }}
        ENDCG
    }}
}}
Fallback Off
}}
'''

def make_particle(name, props, blend="SrcAlpha OneMinusSrcAlpha"):
    props = ensure_prop(props, "_MainTex", '_MainTex ("Particle Texture", 2D) = "white" {}')
    tint = has_prop(props, "_TintColor")
    col = has_prop(props, "_Color")
    if tint:
        cdecl = "fixed4 _TintColor;"
        expr = "2.0 * i.color * _TintColor * tex2D(_MainTex, i.uv)"
    elif col:
        cdecl = "fixed4 _Color;"
        expr = "i.color * _Color * tex2D(_MainTex, i.uv)"
    else:
        cdecl = ""
        expr = "i.color * tex2D(_MainTex, i.uv)"
    return f'''Shader "{name}" {{
{props}
SubShader {{
    Tags {{ "Queue"="Transparent" "IgnoreProjector"="True" "RenderType"="Transparent" }}
    Pass {{
        Blend {blend}
        Cull Off
        Lighting Off
        ZWrite Off
        CGPROGRAM
        #pragma vertex vert
        #pragma fragment frag
        #include "UnityCG.cginc"
        sampler2D _MainTex;
        float4 _MainTex_ST;
        {cdecl}
        struct appdata_t {{ float4 vertex : POSITION; fixed4 color : COLOR; float2 uv : TEXCOORD0; }};
        struct v2f {{ float4 pos : SV_POSITION; fixed4 color : COLOR; float2 uv : TEXCOORD0; }};
        v2f vert(appdata_t v) {{
            v2f o;
            o.pos = UnityObjectToClipPos(v.vertex);
            o.color = v.color;
            o.uv = TRANSFORM_TEX(v.uv, _MainTex);
            return o;
        }}
        fixed4 frag(v2f i) : SV_Target {{ return {expr}; }}
        ENDCG
    }}
}}
Fallback Off
}}
'''

def make_hidden_blit(name, props):
    props = ensure_prop(props, "_MainTex", '_MainTex ("Base (RGB)", 2D) = "white" {}')
    p = "    Pass {\n        CGPROGRAM\n        #pragma vertex vert\n        #pragma fragment frag\n        ENDCG\n    }\n"
    return f'''Shader "{name}" {{
{props}
SubShader {{
    ZTest Always Cull Off ZWrite Off Fog {{ Mode Off }}
    CGINCLUDE
    #include "UnityCG.cginc"
    sampler2D _MainTex;
    struct appdata_t {{ float4 vertex : POSITION; float2 uv : TEXCOORD0; }};
    struct v2f {{ float4 pos : SV_POSITION; float2 uv : TEXCOORD0; }};
    v2f vert(appdata_t v) {{
        v2f o;
        o.pos = UnityObjectToClipPos(v.vertex);
        o.uv = v.uv;
        return o;
    }}
    fixed4 frag(v2f i) : SV_Target {{ return tex2D(_MainTex, i.uv); }}
    ENDCG
{p * 12}}}
Fallback Off
}}
'''

def make_skybox(name, props):
    if re.search(r'\b_Tex\b[^\n]*Cube', props, re.I):
        tdecl = "fixed4 _Tint;" if has_prop(props, "_Tint") else ""
        texpr = "texCUBE(_Tex, i.dir) * _Tint * 2.0" if tdecl else "texCUBE(_Tex, i.dir)"
        return f'''Shader "{name}" {{
{props}
SubShader {{
    Tags {{ "Queue"="Background" "RenderType"="Background" "PreviewType"="Skybox" }}
    Pass {{
        Cull Off ZWrite Off
        CGPROGRAM
        #pragma vertex vert
        #pragma fragment frag
        #include "UnityCG.cginc"
        samplerCUBE _Tex;
        {tdecl}
        struct v2f {{ float4 pos : SV_POSITION; float3 dir : TEXCOORD0; }};
        v2f vert(float4 v : POSITION) {{
            v2f o;
            o.pos = UnityObjectToClipPos(v);
            o.dir = v.xyz;
            return o;
        }}
        fixed4 frag(v2f i) : SV_Target {{ return {texpr}; }}
        ENDCG
    }}
}}
Fallback Off
}}
'''
    return f'''Shader "{name}" {{
{props}
SubShader {{
    Tags {{ "Queue"="Background" "RenderType"="Background" }}
    Pass {{
        Cull Off ZWrite Off
        CGPROGRAM
        #pragma vertex vert
        #pragma fragment frag
        #include "UnityCG.cginc"
        float4 vert(float4 v : POSITION) : SV_POSITION {{ return UnityObjectToClipPos(v); }}
        fixed4 frag() : SV_Target {{ return fixed4(0.02, 0.03, 0.08, 1.0); }}
        ENDCG
    }}
}}
Fallback Off
}}
'''

def make_unlit_opaque(name, props):
    hm = has_prop(props, "_MainTex")
    hc = has_prop(props, "_Color")
    decls = ("sampler2D _MainTex; float4 _MainTex_ST;\n" if hm else "") + ("fixed4 _Color;\n" if hc else "")
    uv_in = "float2 uv : TEXCOORD0;" if hm else ""
    uv_set = "o.uv = TRANSFORM_TEX(v.uv, _MainTex);" if hm else ""
    if hm and hc:
        expr = "tex2D(_MainTex, i.uv) * _Color"
    elif hm:
        expr = "tex2D(_MainTex, i.uv)"
    elif hc:
        expr = "_Color"
    else:
        expr = "i.color"
    return f'''Shader "{name}" {{
{props}
SubShader {{
    Tags {{ "RenderType"="Opaque" }}
    Pass {{
        Lighting Off
        CGPROGRAM
        #pragma vertex vert
        #pragma fragment frag
        #include "UnityCG.cginc"
        {decls}
        struct appdata_t {{ float4 vertex : POSITION; fixed4 color : COLOR; {uv_in} }};
        struct v2f {{ float4 pos : SV_POSITION; fixed4 color : COLOR; {uv_in} }};
        v2f vert(appdata_t v) {{
            v2f o;
            o.pos = UnityObjectToClipPos(v.vertex);
            o.color = v.color;
            {uv_set}
            return o;
        }}
        fixed4 frag(v2f i) : SV_Target {{ return {expr}; }}
        ENDCG
    }}
}}
Fallback Off
}}
'''

def make_lit_surface(name, props, mode="opaque"):
    hm = has_prop(props, "_MainTex")
    hc = has_prop(props, "_Color")
    hcut = has_prop(props, "_Cutoff")
    if mode == "cutout" and hcut:
        tags = 'Tags { "Queue"="AlphaTest" "RenderType"="TransparentCutout" }'
        pragma = "#pragma surface surf Lambert alphatest:_Cutoff"
    elif mode == "transparent":
        tags = 'Tags { "Queue"="Transparent" "RenderType"="Transparent" }'
        pragma = "#pragma surface surf Lambert alpha:fade"
    else:
        tags = 'Tags { "RenderType"="Opaque" }'
        pragma = "#pragma surface surf Lambert"
    in_fields = "float2 uv_MainTex;" if hm else "float4 color : COLOR;"
    decls = ("sampler2D _MainTex;\n" if hm else "") + ("fixed4 _Color;\n" if hc else "")
    if hm and hc:
        c_line = "fixed4 c = tex2D(_MainTex, IN.uv_MainTex) * _Color;"
    elif hm:
        c_line = "fixed4 c = tex2D(_MainTex, IN.uv_MainTex);"
    elif hc:
        c_line = "fixed4 c = _Color;"
    else:
        c_line = "fixed4 c = IN.color;"
    return f'''Shader "{name}" {{
{props}
SubShader {{
    {tags}
    LOD 200
    CGPROGRAM
    {pragma}
    {decls}
    struct Input {{ {in_fields} }};
    void surf(Input IN, inout SurfaceOutput o) {{
        {c_line}
        o.Albedo = c.rgb;
        o.Alpha = c.a;
    }}
    ENDCG
}}
Fallback "Mobile/VertexLit"
}}
'''

counts = {}
for root, _, files in os.walk(ASSETS_DIR):
    for fn in files:
        if not fn.endswith(".shader"):
            continue
        fp = os.path.join(root, fn)
        txt = open(fp, "r", encoding="utf-8", errors="ignore").read()
        if "DummyShaderTextExporter" not in txt:
            continue
        m = re.search(r'Shader\s+"([^"]+)"', txt)
        if not m:
            continue
        name = m.group(1)
        nl = name.lower()
        props = extract_properties(txt)

        if nl.startswith("unlit/text") or nl.startswith("unlit/dynamic font"):
            out, cat = make_ngui_font(name, props), "ngui_font"
        elif nl.startswith("unlit/depth"):
            out, cat = make_depth(name, props), "ngui_depth"
        elif nl.startswith("unlit/additive"):
            out, cat = make_ngui_unlit(name, props, "SrcAlpha One"), "ngui_add"
        elif nl.startswith("unlit/premultiplied"):
            out, cat = make_ngui_unlit(name, props, "One OneMinusSrcAlpha"), "ngui_premul"
        elif nl.startswith("unlit/masked"):
            out, cat = make_ngui_unlit(name, props, "SrcAlpha OneMinusSrcAlpha", masked=True), "ngui_masked"
        elif nl.startswith("unlit/transparent") or nl.startswith("gui/") or nl.startswith("sprites/"):
            out, cat = make_ngui_unlit(name, props, "SrcAlpha OneMinusSrcAlpha"), "ngui_trans"
        elif nl.startswith("unlit/"):
            out, cat = make_unlit_opaque(name, props), "unlit_opaque"
        elif "explode" in nl or ("particle" in nl and "additive" in nl):
            out, cat = make_particle(name, props, "SrcAlpha One"), "particle_add"
        elif "particle" in nl and "premult" in nl:
            out, cat = make_particle(name, props, "One OneMinusSrcAlpha"), "particle_premul"
        elif "particle" in nl and "multiply" in nl:
            out, cat = make_particle(name, props, "DstColor Zero"), "particle_mul"
        elif "particle" in nl:
            out, cat = make_particle(name, props, "SrcAlpha OneMinusSrcAlpha"), "particle_alpha"
        elif nl.startswith("hidden/"):
            out, cat = make_hidden_blit(name, props), "hidden_blit"
        elif nl.startswith("skybox/"):
            out, cat = make_skybox(name, props), "skybox"
        elif "cutout" in nl:
            out, cat = make_lit_surface(name, props, "cutout"), "lit_cutout"
        elif "transparent" in nl:
            out, cat = make_lit_surface(name, props, "transparent"), "lit_trans"
        else:
            out, cat = make_lit_surface(name, props, "opaque"), "lit_opaque"

        open(fp, "w", encoding="utf-8").write(out)
        counts[cat] = counts.get(cat, 0) + 1

print("FIXED DUMMY SHADERS:", sum(counts.values()), counts)
