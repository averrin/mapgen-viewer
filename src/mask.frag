uniform sampler2D mask;
uniform sampler2D texture;

void main()
{
    vec2 uv = gl_TexCoord[0].xy;
    gl_FragColor = texture2D(texture, uv) * texture2D(mask, uv).a;
}
