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
constexpr std::string_view kMaterializedPosition =
    "mosaic.androidx.RecyclerView:materializedPosition";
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

    auto attachFragmentRoot = [&](AndroidObjectHandle adapterHandle,
                                  AndroidObjectHandle itemView,
                                  bool& attached) -> core::Status {
        attached = false;
        const auto* adapter = object(adapterHandle);
        if (adapter == nullptr || object(itemView) == nullptr) return core::Status::ok();

        AndroidObjectHandle fragmentView = 0;
        AndroidObjectHandle fragmentHandle = 0;
        for (const auto& [field, value] : adapter->instanceFields) {
            if (field.find("->mFragments:Landroidx/collection/LongSparseArray;") == std::string::npos ||
                value.kind != DexValueKind::ObjectReference || value.bits == 0)
                continue;
            const auto* fragments = object(static_cast<AndroidObjectHandle>(value.bits));
            if (fragments == nullptr) continue;
            for (const auto& [arrayField, arrayValue] : fragments->instanceFields) {
                if (arrayField.find("->mValues:[Ljava/lang/Object;") == std::string::npos ||
                    arrayValue.kind != DexValueKind::ObjectReference || arrayValue.bits == 0)
                    continue;
                const auto* values = object(static_cast<AndroidObjectHandle>(arrayValue.bits));
                if (values == nullptr) continue;
                for (const auto& element : values->arrayElements) {
                    if (element.kind != DexValueKind::ObjectReference || element.bits == 0) continue;
                    const auto candidateHandle = static_cast<AndroidObjectHandle>(element.bits);
                    const auto* candidate = object(candidateHandle);
                    if (candidate == nullptr) continue;
                    for (const auto& [fragmentField, fragmentValue] : candidate->instanceFields) {
                        if (fragmentField.find("->mView:Landroid/view/View;") == std::string::npos ||
                            fragmentValue.kind != DexValueKind::ObjectReference || fragmentValue.bits == 0)
                            continue;
                        const auto candidateView = static_cast<AndroidObjectHandle>(fragmentValue.bits);
                        const auto* view = object(candidateView);
                        if (view == nullptr) continue;
                        const auto parent = view->instanceFields.find(std::string(kParentField));
                        if (parent != view->instanceFields.end() && parent->second.bits != 0 &&
                            parent->second.bits != itemView)
                            continue;
                        fragmentHandle = candidateHandle;
                        fragmentView = candidateView;
                        break;
                    }
                    if (fragmentView != 0) break;
                }
                if (fragmentView != 0) break;
            }
            if (fragmentView != 0) break;
        }
        if (fragmentView == 0) return core::Status::ok();

        auto* fragmentRoot = mutableObject(fragmentView);
        if (fragmentRoot == nullptr) return invalid("Fragment root view became invalid");
        fragmentRoot->instanceFields[std::string(kParentField)] =
            {DexValueKind::ObjectReference, itemView};
        auto* item = mutableObject(itemView);
        if (item == nullptr) return invalid("Fragment ViewHolder itemView became invalid while attaching fragment");
        if (std::find(item->children.begin(), item->children.end(), fragmentView) == item->children.end())
            item->children.push_back(fragmentView);
        AndroidObjectHandle fragmentParams = 0;
        auto status = ensureLayoutParamsForParent(itemView, fragmentView, fragmentParams);
        if (!status) return status;
        if (auto* fragment = mutableObject(fragmentHandle); fragment != nullptr) {
            fragment->instanceFields["Landroidx/fragment/app/Fragment;->mContainer:Landroid/view/ViewGroup;"] =
                {DexValueKind::ObjectReference, itemView};
        }
        attached = true;
        return core::Status::ok();
    };

    std::vector<AndroidObjectHandle> recyclerHandles;
    recyclerHandles.reserve(objects_.size());
    for (const auto& info : objects_) {
        // Most runtime objects are Strings, resources, collections, etc. Avoid a
        // hierarchy walk for them: only a View can possibly be a RecyclerView.
        if (!isViewKind(info.kind)) continue;
        bool isRecycler = false;
        auto status = isDescriptorAssignableFrom(kRecyclerView, info.classDescriptor, isRecycler);
        if (!status) return status;
        if (isRecycler) recyclerHandles.push_back(info.handle);
    }

    for (const AndroidObjectHandle recyclerHandle : recyclerHandles) {
        const auto* recycler = object(recyclerHandle);
        if (recycler == nullptr) continue;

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

        // ViewPager2 keeps the selected adapter position on its parent. Remember which
        // position our semantic RecyclerView child represents so a later setCurrentItem()
        // can replace the visible holder instead of keeping page 0 forever.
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

        if (!recycler->children.empty()) {
            const auto materialized = recycler->instanceFields.find(std::string(kMaterializedPosition));
            if (materialized == recycler->instanceFields.end()) {
                // A holder created by AndroidX before Mosaic's semantic reconciliation is
                // necessarily the pager's current position. Adopt it and remember that fact.
                bool attached = false;
                status = attachFragmentRoot(adapterHandle, recycler->children.front(), attached);
                if (!status) return status;
                auto* mutableRecycler = mutableObject(recyclerHandle);
                if (mutableRecycler == nullptr) return invalid("RecyclerView became invalid while adopting ViewPager2 page");
                mutableRecycler->instanceFields[std::string(kMaterializedPosition)] =
                    {DexValueKind::Int32, position};
                outChanged = outChanged || attached;
                continue;
            }
            if (static_cast<uint32_t>(materialized->second.bits) == position) {
                bool attached = false;
                status = attachFragmentRoot(adapterHandle, recycler->children.front(), attached);
                if (!status) return status;
                outChanged = outChanged || attached;
                continue;
            }

            // The selected ViewPager2 page changed. Detach the old semantic holder; the
            // FragmentStateAdapter path below will bind the new position and reattach the
            // matching Fragment.mView to its new FrameLayout container.
            const auto staleChildren = recycler->children;
            for (const auto staleChild : staleChildren) {
                if (auto* child = mutableObject(staleChild); child != nullptr)
                    child->instanceFields[std::string(kParentField)] =
                        {DexValueKind::ObjectReference, 0u};
            }
            auto* mutableRecycler = mutableObject(recyclerHandle);
            if (mutableRecycler == nullptr) return invalid("RecyclerView became invalid while switching ViewPager2 page");
            mutableRecycler->children.clear();
            outChanged = true;
        }

        // FragmentStateAdapter is a hot path during every ViewPager2 layout. Mosaic already
        // models the visible ViewHolder/Fragment relationship below, so materialize the
        // current page directly even when AndroidX has created a real LayoutManager. The
        // layout engine then uses the semantic RecyclerView fast path instead of re-running
        // the full RecyclerView recycling state machine in interpreted DEX.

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

        // FragmentStateAdapter may have completed Fragment.onCreateView without attaching
        // Fragment.mView to the FrameLayout owned by the ViewHolder. AndroidX normally does
        // that from its FragmentViewLifecycleOwner/container bridge; preserve that semantic
        // relationship here so host presenters can actually reach the fragment subtree.
        AndroidObjectHandle fragmentView = 0;
        AndroidObjectHandle fragmentHandle = 0;
        const auto* attachedAdapter = object(adapterHandle);
        if (attachedAdapter == nullptr)
            return invalid("FragmentStateAdapter became invalid while attaching fragment");
        for (const auto& [field, value] : attachedAdapter->instanceFields) {
            if (field.find("->mFragments:Landroidx/collection/LongSparseArray;") == std::string::npos ||
                value.kind != DexValueKind::ObjectReference || value.bits == 0)
                continue;
            const auto* fragments = object(static_cast<AndroidObjectHandle>(value.bits));
            if (fragments == nullptr) continue;
            for (const auto& [arrayField, arrayValue] : fragments->instanceFields) {
                if (arrayField.find("->mValues:[Ljava/lang/Object;") == std::string::npos ||
                    arrayValue.kind != DexValueKind::ObjectReference || arrayValue.bits == 0)
                    continue;
                const auto* values = object(static_cast<AndroidObjectHandle>(arrayValue.bits));
                if (values == nullptr) continue;
                for (const auto& element : values->arrayElements) {
                    if (element.kind != DexValueKind::ObjectReference || element.bits == 0) continue;
                    const auto candidateHandle = static_cast<AndroidObjectHandle>(element.bits);
                    const auto* candidate = object(candidateHandle);
                    if (candidate == nullptr) continue;
                    for (const auto& [fragmentField, fragmentValue] : candidate->instanceFields) {
                        if (fragmentField.find("->mView:Landroid/view/View;") == std::string::npos ||
                            fragmentValue.kind != DexValueKind::ObjectReference || fragmentValue.bits == 0)
                            continue;
                        const auto candidateView = static_cast<AndroidObjectHandle>(fragmentValue.bits);
                        const auto* view = object(candidateView);
                        if (view == nullptr) continue;
                        const auto parent = view->instanceFields.find(std::string(kParentField));
                        if (parent != view->instanceFields.end() && parent->second.bits != 0 &&
                            parent->second.bits != itemView)
                            continue;
                        fragmentHandle = candidateHandle;
                        fragmentView = candidateView;
                        break;
                    }
                    if (fragmentView != 0) break;
                }
                if (fragmentView != 0) break;
            }
            if (fragmentView != 0) break;
        }
        if (fragmentView != 0) {
            auto* fragmentRoot = mutableObject(fragmentView);
            if (fragmentRoot == nullptr) return invalid("Fragment root view became invalid");
            fragmentRoot->instanceFields[std::string(kParentField)] =
                {DexValueKind::ObjectReference, itemView};
            item = mutableObject(itemView);
            if (item == nullptr) return invalid("Fragment ViewHolder itemView became invalid while attaching fragment");
            if (std::find(item->children.begin(), item->children.end(), fragmentView) == item->children.end())
                item->children.push_back(fragmentView);
            AndroidObjectHandle fragmentParams = 0;
            status = ensureLayoutParamsForParent(itemView, fragmentView, fragmentParams);
            if (!status) return status;
            if (auto* fragment = mutableObject(fragmentHandle); fragment != nullptr) {
                fragment->instanceFields["Landroidx/fragment/app/Fragment;->mContainer:Landroid/view/ViewGroup;"] =
                    {DexValueKind::ObjectReference, itemView};
            }
        }

        item->instanceFields[std::string(kParentField)] =
            {DexValueKind::ObjectReference, recyclerHandle};
        auto* recyclerMutable = mutableObject(recyclerHandle);
        if (recyclerMutable == nullptr) return invalid("RecyclerView became invalid while attaching ViewHolder");
        recyclerMutable->children = {itemView};
        recyclerMutable->instanceFields[std::string(kMaterializedPosition)] =
            {DexValueKind::Int32, position};
        AndroidObjectHandle params = 0;
        status = ensureLayoutParamsForParent(recyclerHandle, itemView, params);
        if (!status) return status;
        auto* layoutParams = mutableObject(params);
        if (layoutParams == nullptr)
            return invalid("RecyclerView item LayoutParams became invalid");
        layoutParams->instanceFields[
            "Landroidx/recyclerview/widget/RecyclerView$LayoutParams;->mViewHolder:Landroidx/recyclerview/widget/RecyclerView$ViewHolder;"] =
            {DexValueKind::ObjectReference, holderHandle};
        outChanged = true;
    }
    return core::Status::ok();
}

}  // namespace mosaic::android
