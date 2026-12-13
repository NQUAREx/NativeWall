// Aurora — пример шейдерных обоев NativeWall.
// Пишется как на Shadertoy: функция mainImage получает координату пикселя
// (0,0 — левый нижний угол) и возвращает цвет. Доступно:
//   iResolution (float2), iTime, iTimeDelta, iFrame
//   и все параметры из [Params] в wallpaper.ini под своими именами (ColorA, Speed, ...).
// Сохраните файл, и обои перезагрузятся сами. Ошибки компиляции видны в окне настроек.

float4 mainImage(float2 fragCoord)
{
    float2 uv = fragCoord / iResolution;
    float t = iTime * Speed;

    float3 col = lerp(float3(0.004, 0.006, 0.016), float3(0.015, 0.02, 0.05), uv.y);
    [unroll] for (int i = 0; i < 3; i++)
    {
        float fi = i;
        float y = 0.58 + 0.10 * sin(uv.x * 2.6 + t * 0.7 + fi * 1.9)
                       + 0.04 * sin(uv.x * 6.3 - t * 1.1 + fi * 0.7);
        float d = uv.y - y;
        float band = exp(-d * d * (90.0 + 40.0 * fi)) * (0.55 + 0.45 * sin(uv.x * 9.0 + t * 1.3 + fi * 2.1));
        band *= smoothstep(-0.25, 0.05, d);           // мягкий низ, «занавес» вверх
        col += band * lerp(ColorA, ColorB, fi / 2.0) * Intensity;
    }
    return float4(col, 1.0);
}
