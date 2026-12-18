#pragma once
#include <volk.h>

// Commands recorded by YD on the rendering thread. One multi-draw counts as
// one API call. Third-party overlays and queue submission are outside scope.
namespace commands {
struct Counts { uint32_t draws=0, dispatches=0; };
inline thread_local Counts counts;

inline void draw(VkCommandBuffer cmd,uint32_t vertices,uint32_t instances,uint32_t vertex,uint32_t instance) {
    ++counts.draws;
    vkCmdDraw(cmd,vertices,instances,vertex,instance);
}
inline void indexed(VkCommandBuffer cmd,uint32_t indices,uint32_t instances,uint32_t first,int32_t offset,uint32_t instance) {
    ++counts.draws;
    vkCmdDrawIndexed(cmd,indices,instances,first,offset,instance);
}
inline void indirect(VkCommandBuffer cmd,VkBuffer buffer,VkDeviceSize offset,uint32_t count,uint32_t stride) {
    ++counts.draws;
    vkCmdDrawIndirect(cmd,buffer,offset,count,stride);
}
inline void indexed_indirect(VkCommandBuffer cmd,VkBuffer buffer,VkDeviceSize offset,uint32_t count,uint32_t stride) {
    ++counts.draws;
    vkCmdDrawIndexedIndirect(cmd,buffer,offset,count,stride);
}
inline void dispatch(VkCommandBuffer cmd,uint32_t x,uint32_t y,uint32_t z) {
    ++counts.dispatches;
    vkCmdDispatch(cmd,x,y,z);
}
}
