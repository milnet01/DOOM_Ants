// Cheap integer hash (PCG) of x, for stochastic sampling; callers scale it to a float.
// No include guard: include it once per shader.
uint pcgHash(uint x)
{
    uint state = x * 747796405u + 2891336453u;
    uint word  = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}
