// The first 80 bytes of FloraBlock are five VkDrawIndirectCommands.
// Every overshoot clamps the count before the compute-to-indirect barrier.
// An out-of-range ticket never grants permission to write a plant.
layout(buffer_reference, scalar) buffer FloraCounters { uvec4 draws[5]; };
uint reserve_plant(FloraCounters f, uint kind) {
    uint i = atomicAdd(f.draws[kind].y, 1u);
    if (i >= FLORA_CAP[kind]) atomicMin(f.draws[kind].y, FLORA_CAP[kind]);
    return i;
}
