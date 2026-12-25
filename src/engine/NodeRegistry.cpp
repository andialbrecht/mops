#include "NodeRegistry.h"

namespace mops
{

void NodeRegistry::add (NodeDescriptor descriptor)
{
    const auto type = descriptor.type;

    if (const auto it = indexByType.find (type); it != indexByType.end())
    {
        descriptors[it->second] = std::move (descriptor);
        return;
    }

    indexByType[type] = descriptors.size();
    descriptors.push_back (std::move (descriptor));
}

const NodeDescriptor* NodeRegistry::find (const std::string& type) const
{
    const auto it = indexByType.find (type);
    return it != indexByType.end() ? &descriptors[it->second] : nullptr;
}

NodeRegistry createDefaultRegistry()
{
    NodeRegistry registry;
    registerBuiltInNodes (registry);
    return registry;
}

} // namespace mops
