#pragma once

#include "NodeDescriptor.h"

#include <map>
#include <string>
#include <vector>

namespace mops
{

/** The catalogue of available node types. */
class NodeRegistry
{
public:
    void add (NodeDescriptor descriptor);

    const NodeDescriptor* find (const std::string& type) const;

    /** Descriptors in registration order, which is also the order the palette shows them. */
    const std::vector<NodeDescriptor>& all() const noexcept { return descriptors; }

private:
    std::vector<NodeDescriptor> descriptors;
    std::map<std::string, size_t> indexByType;
};

/** Registers every node type that ships with mops: the scripts bundled into the
    binary, and the one node type whose script the patch itself carries. */
void registerBuiltInNodes (NodeRegistry& registry);

/** A registry with the built-ins already in it. */
NodeRegistry createDefaultRegistry();

} // namespace mops
