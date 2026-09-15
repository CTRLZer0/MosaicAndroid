#include <mosaicandroid/execution/AndroidExecution.h>
#include "../../../core/AndroidExecutionInternal.h"

#include <algorithm>
#include <array>
#include <string>
#include <vector>

namespace mosaic::android {
using namespace execution_detail;

namespace {
constexpr std::string_view kRecyclerView = "Landroidx/recyclerview/widget/RecyclerView;";
constexpr std::string_view kFragmentStateAdapter = "Landroidx/viewpager2/adapter/FragmentStateAdapter;";
constexpr std::string_view kAdapterField =
    "Landroidx/recyclerview/widget/RecyclerView;->mAdapter:Landroidx/recyclerview/widget/RecyclerView$Adapter;";
constexpr std::string_view kCurrentItemField =
    "Landroidx/viewpager2/widget/ViewPager2;->mCurrentItem:I";
constexpr std::string_view kParentField = "android.view.View:parent";
}

core::Status AndroidExecutionContext::materializeVisibleAdapterContent(bool& outChanged) {
    outChanged = false;

    auto invokeVirtual = [&](AndroidObjectHandle receiver, std::string_view name,
                             std::string_view prototype, std::span<const DexRegister> words,
                             DexResult& out) -> core::Status {
        const LoadedDex* dex = nullptr;
        DexMethodDefinition method;
        std::string frameworkClass;
        auto status = resolveVirtualTarget(receiver, name, prototype, dex, method, frameworkClass);
        if (!status) return status;
        if (dex == nullptr)
            return unsupported("adapter/fragment lifecycle resolved only to framework semantics: " +
                               std::string(name));
        return executeDefinedMethodInternal(*dex, method, words, 0, out);
    };

    auto contextForView = [&](AndroidObjectHandle start) -> AndroidObjectHandle {
        AndroidObjectHandle current = start;
        for (unsigned depth = 0; current != 0 && depth < 64; ++depth) {
            const auto* info = object(current);
            if (info == nullptr) break;
            if (info->contextHandle != 0) return info->contextHandle;
            const auto parent = info->instanceFields.find(std::string(kParentField));
            if (parent == info->instanceFields.end() || parent->second.kind != DexValueKind::ObjectReference)
                break;
            current = static_cast<AndroidObjectHandle>(parent->second.bits);
        }
        return 0;
    };

    std::vector<AndroidObjectHandle> recyclerHandles;
    recyclerHandles.reserve(objects_.size());
    for (const auto& info : objects_) {
        // Most runtime objects are Strings, resources, collections, etc. Avoid a
        // hierarchy walk for them: only a View can possibly be a RecyclerView.
        if (!isViewKind(info.kind) || !info.children.empty()) continue;
        bool isRecycler = false;
        auto status = isDescriptorAssignableFrom(kRecyclerView, info.classDescriptor, isRecycler);
        if (!status) return status;
        if (isRecycler) recyclerHandles.push_back(info.handle);
    }

    for (const AndroidObjectHandle recyclerHandle : recyclerHandles) {
        const auto* recycler = object(recyclerHandle);
        if (recycler == nullptr || !recycler->children.empty()) continue;
        const auto adapterIt = recycler->instanceFields.find(std::string(kAdapterField));
        if (adapterIt == recycler->instanceFields.end() ||
            adapterIt->second.kind != DexValueKind::ObjectReference || adapterIt->second.bits == 0)
            continue;
        const AndroidObjectHandle adapterHandle = static_cast<AndroidObjectHandle>(adapterIt->second.bits);
        const auto* adapter = object(adapterHandle);
        if (adapter == nullptr) continue;

        bool fragmentAdapter = false;
        auto status = isDescriptorAssignableFrom(kFragmentStateAdapter, adapter->classDescriptor, fragmentAdapter);
        if (!status) return status;
        if (!fragmentAdapter) continue;

        uint32_t position = 0;
        const auto parentIt = recycler->instanceFields.find(std::string(kParentField));
        if (parentIt != recycler->instanceFields.end() && parentIt->second.bits != 0) {
            const auto* pager = object(static_cast<AndroidObjectHandle>(parentIt->second.bits));
            if (pager != nullptr) {
                const auto currentIt = pager->instanceFields.find(std::string(kCurrentItemField));
                if (currentIt != pager->instanceFields.end())
                    position = static_cast<uint32_t>(currentIt->second.bits);
            }
        }

        const DexRegister countWords[] = {adapterHandle};
        DexResult countResult;
        status = invokeVirtual(adapterHandle, "getItemCount", "()I", countWords, countResult);
        if (!status) return status;
        if (countResult.kind != DexValueKind::Int32 || position >= countResult.bits) continue;

        // Let FragmentStateAdapter create/bind/attach its own ViewHolder. This executes
        // AndroidX's real FragmentManager path instead of calling Fragment callbacks directly.
        const DexRegister createHolderWords[] = {adapterHandle, recyclerHandle, 0u};
        DexResult holderResult;
        status = invokeVirtual(adapterHandle, "createViewHolder",
                               "(Landroid/view/ViewGroup;I)Landroidx/recyclerview/widget/RecyclerView$ViewHolder;",
                               createHolderWords, holderResult);
        if (!status) return status;
        if (holderResult.kind != DexValueKind::ObjectReference || holderResult.bits == 0)
            return invalid("RecyclerView.Adapter.createViewHolder returned invalid ViewHolder");
        const AndroidObjectHandle holderHandle = static_cast<AndroidObjectHandle>(holderResult.bits);

        const DexRegister bindWords[] = {adapterHandle, holderHandle, position};
        DexResult bindResult;
        status = invokeVirtual(adapterHandle, "bindViewHolder",
                               "(Landroidx/recyclerview/widget/RecyclerView$ViewHolder;I)V",
                               bindWords, bindResult);
        if (!status) return status;
        if (bindResult.kind != DexValueKind::Void)
            return invalid("RecyclerView.Adapter.bindViewHolder returned non-void");

        const DexRegister attachWords[] = {adapterHandle, holderHandle};
        DexResult attachResult;
        status = invokeVirtual(adapterHandle, "onViewAttachedToWindow",
                               "(Landroidx/recyclerview/widget/RecyclerView$ViewHolder;)V",
                               attachWords, attachResult);
        if (!status) return status;
        if (attachResult.kind != DexValueKind::Void)
            return invalid("FragmentStateAdapter.onViewAttachedToWindow returned non-void");

        const auto* holder = object(holderHandle);
        if (holder == nullptr) return invalid("Fragment ViewHolder became invalid");
        AndroidObjectHandle itemView = 0;
        for (const auto& [field, value] : holder->instanceFields) {
            if (field.find("->itemView:Landroid/view/View;") != std::string::npos &&
                value.kind == DexValueKind::ObjectReference) {
                itemView = static_cast<AndroidObjectHandle>(value.bits);
                break;
            }
        }
        if (itemView == 0 || object(itemView) == nullptr)
            return invalid("Fragment ViewHolder has no itemView");

        auto* item = mutableObject(itemView);
        if (item == nullptr) return invalid("Fragment ViewHolder itemView became invalid");
        item->instanceFields[std::string(kParentField)] =
            {DexValueKind::ObjectReference, recyclerHandle};
        auto* recyclerMutable = mutableObject(recyclerHandle);
        if (recyclerMutable == nullptr) return invalid("RecyclerView became invalid while attaching ViewHolder");
        recyclerMutable->children = {itemView};
        AndroidObjectHandle params = 0;
        status = ensureLayoutParamsForParent(recyclerHandle, itemView, params);
        if (!status) return status;
        outChanged = true;
    }
    return core::Status::ok();
}

}  // namespace mosaic::android
