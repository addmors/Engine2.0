// Cook-Torrance BRDF: GGX distribution, Smith visibility, Schlick Fresnel.
vec3 pbrDirect(vec3 albedo, vec3 n, vec3 v, vec3 l, float metallic, float roughness)
{
    const float pi = 3.14159265359;
    metallic = clamp(metallic, 0.0, 1.0);
    roughness = clamp(roughness, 0.045, 1.0);
    float nl = max(dot(n, l), 0.0);
    float nv = max(dot(n, v), 0.0001);
    vec3 sum = l + v;
    vec3 h = sum * inversesqrt(max(dot(sum, sum), 0.000001));
    float nh = max(dot(n, h), 0.0);
    float vh = max(dot(v, h), 0.0);
    float a = roughness * roughness;
    float a2 = a * a;
    float d = nh * nh * (a2 - 1.0) + 1.0;
    float distribution = a2 / max(pi * d * d, 0.0000001);
    float gv = 2.0 * nv / (nv + sqrt(a2 + (1.0 - a2) * nv * nv));
    float gl = 2.0 * nl / max(nl + sqrt(a2 + (1.0 - a2) * nl * nl), 0.000001);
    vec3 f0 = mix(vec3(0.04), albedo, metallic);
    vec3 fresnel = f0 + (1.0 - f0) * pow(1.0 - vh, 5.0);
    vec3 specular = distribution * gv * gl * fresnel / max(4.0 * nv * nl, 0.000001);
    vec3 diffuse = (1.0 - fresnel) * (1.0 - metallic) * albedo / pi;
    return (diffuse + specular) * nl;
}
