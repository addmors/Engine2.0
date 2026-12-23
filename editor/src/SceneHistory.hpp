#pragma once
#include <engine/scene/SceneDocument.hpp>
#include <algorithm>
#include <optional>
#include <set>
#include <type_traits>
#include <variant>

namespace editor::detail
{
    class SceneHistory
    {
        struct ComponentEdit
        {
            engine::EntityId id;
            std::optional<engine::ComponentDescription> before, after;
            bool patch = false;
        };
        struct ParentEdit { engine::EntityId id, before, after; };
        struct EntityEdit
        {
            engine::EntityDescription object;
            size_t position;
            bool created;
        };
        using Operation = std::variant<ComponentEdit, ParentEdit, EntityEdit>;
        struct Entry
        {
            std::vector<Operation> operations;
            size_t before = 0, after = 0;
        };
        engine::SceneDocument *owner = nullptr;
        engine::Scene *runtime = nullptr;
        engine::AssetStore *assets = nullptr;
        std::map<engine::EntityId, size_t> index;
        std::vector<Entry> past, future;
        std::optional<Entry> start;
        bool grouping = false;
        size_t current = 0, serial = 0;

        void bind(engine::SceneDocument &doc)
        {
            if (owner && owner != &doc) { throw std::runtime_error("History belongs to another scene"); }
            if (!owner)
            {
                std::map<engine::EntityId, size_t> next;
                for (size_t i = 0; i < doc.entities.size(); ++i) { next.emplace(doc.entities[i].id, i); }
                index.swap(next);
                owner = &doc;
            }
        }
        engine::EntityDescription &object(engine::SceneDocument &doc, engine::EntityId id)
        {
            bind(doc);
            return doc.entities.at(index.at(id));
        }
        static const std::string &componentType(const ComponentEdit &edit)
        { return edit.after ? edit.after->type : edit.before->type; }
        static bool empty(const Operation &operation)
        {
            return std::visit([](const auto &edit) {
                using T = std::decay_t<decltype(edit)>;
                if constexpr (std::is_same_v<T, EntityEdit>) { return false; }
                else { return edit.before == edit.after; }
            }, operation);
        }
        static void reserve(std::vector<Entry> &entries)
        {
            if (entries.size() == entries.capacity())
            { entries.reserve(std::max(size_t{1}, entries.size() * 2)); }
        }
        void executeRuntime(const Operation &operation, bool forward)
        {
            if (!runtime) { return; }
            std::visit([&](const auto &edit) {
                using T = std::decay_t<decltype(edit)>;
                if constexpr (std::is_same_v<T, ComponentEdit>)
                {
                    const auto &from = forward ? edit.before : edit.after;
                    const auto &to = forward ? edit.after : edit.before;
                    if (!to) { runtime->removeComponent(edit.id, from->type, assets); }
                    else if (!from) { runtime->addComponent(edit.id, *to, assets); }
                    else {
                        auto component = *to;
                        if (edit.patch) {
                            component = object(*owner, edit.id).components.at(to->type);
                            for (const auto &[name, value] : to->properties) { component.properties[name] = value; }
                        }
                        runtime->setComponent(edit.id, component, assets);
                    }
                }
                else if constexpr (std::is_same_v<T, ParentEdit>)
                { runtime->setParent(edit.id, forward ? edit.after : edit.before); }
                else
                {
                    if (edit.created == forward) { runtime->createEntity(edit.object, assets); }
                    else { runtime->removeEntity(edit.object.id); }
                }
            }, operation);
        }
        void execute(engine::SceneDocument &doc, const Entry &entry, bool forward)
        {
            // Allocate authoring storage before changing the runtime.
            struct ComponentValue
            {
                engine::EntityId id;
                std::string type;
                std::map<std::string, engine::ComponentDescription> value;
            };
            std::vector<ComponentValue> components;
            std::vector<engine::EntityDescription> inserted;
            std::vector<const EntityEdit *> insertions;
            std::set<engine::EntityId> removed;
            for (const auto &operation : entry.operations)
            {
                if (const auto *edit = std::get_if<ComponentEdit>(&operation))
                {
                    const auto &to = forward ? edit->after : edit->before;
                    auto &value = components.emplace_back(ComponentValue{edit->id, componentType(*edit), {}});
                    if (to) {
                        auto component = *to;
                        if (edit->patch) {
                            component = object(doc, edit->id).components.at(to->type);
                            for (const auto &[name, property] : to->properties) { component.properties[name] = property; }
                        }
                        value.value.emplace(to->type, std::move(component));
                    }
                }
                if (const auto *edit = std::get_if<EntityEdit>(&operation))
                {
                    if (edit->created == forward) { insertions.push_back(edit); }
                    else { removed.insert(edit->object.id); }
                }
            }
            std::map<engine::EntityId, size_t> next;
            std::vector<engine::EntityDescription> storage;
            const bool structural = !insertions.empty() || !removed.empty();
            if (structural)
            {
                std::ranges::sort(insertions, {}, &EntityEdit::position);
                for (const auto *edit : insertions) { inserted.push_back(edit->object); }
                const auto count = doc.entities.size() - removed.size() + insertions.size();
                size_t source = 0, insertion = 0;
                for (size_t position = 0; position < count; ++position)
                {
                    if (insertion < insertions.size() && insertions[insertion]->position == position)
                    { next.emplace(insertions[insertion++]->object.id, position); }
                    else
                    {
                        while (source < doc.entities.size() && removed.contains(doc.entities[source].id)) { ++source; }
                        next.emplace(doc.entities.at(source++).id, position);
                    }
                }
                storage.resize(count, engine::EntityDescription{{}, {}, {}});
            }
            size_t completed = 0;
            const auto operationAt = [&](size_t position) -> const Operation & {
                return entry.operations[forward ? position : entry.operations.size() - position - 1];
            };
            try
            {
                for (; completed < entry.operations.size(); ++completed)
                { executeRuntime(operationAt(completed), forward); }
            }
            catch (...)
            {
                // Failed Scene operations retain their old value; reverse earlier ones.
                while (completed) { executeRuntime(operationAt(--completed), !forward); }
                throw;
            }
            if (structural)
            {
                for (auto &item : doc.entities)
                {
                    const auto found = next.find(item.id);
                    if (found != next.end()) { storage[found->second] = std::move(item); }
                }
                for (auto &item : inserted) { storage[next.at(item.id)] = std::move(item); }
                doc.entities.swap(storage);
                index.swap(next);
            }
            for (auto &value : components)
            {
                auto &target = doc.entities[index.at(value.id)].components;
                if (value.value.empty()) { target.erase(value.type); }
                else if (const auto found = target.find(value.type); found != target.end())
                { std::swap(found->second, value.value.begin()->second); }
                else { target.insert(value.value.extract(value.value.begin())); }
            }
            for (const auto &operation : entry.operations)
            {
                if (const auto *edit = std::get_if<ParentEdit>(&operation))
                { doc.entities[index.at(edit->id)].parent = forward ? edit->after : edit->before; }
            }
        }
        void record(engine::SceneDocument &doc, Entry entry, bool structural = false)
        {
            bind(doc);
            std::erase_if(entry.operations, empty);
            if (entry.operations.empty()) { return; }
            if (structural) { commit(doc); }
            entry.before = current;
            entry.after = serial + 1;
            std::optional<Entry> combined;
            if (grouping)
            {
                combined = start ? *start : Entry{{}, current, serial + 1};
                for (const auto &operation : entry.operations)
                {
                    const auto found = std::ranges::find_if(combined->operations, [&](const Operation &old) {
                        if (const auto *edit = std::get_if<ComponentEdit>(&operation))
                        {
                            const auto *previous = std::get_if<ComponentEdit>(&old);
                            return previous && previous->id == edit->id && componentType(*previous) == componentType(*edit);
                        }
                        if (const auto *edit = std::get_if<ParentEdit>(&operation))
                        {
                            const auto *previous = std::get_if<ParentEdit>(&old);
                            return previous && previous->id == edit->id;
                        }
                        return false;
                    });
                    if (found == combined->operations.end()) { combined->operations.push_back(operation); }
                    else if (const auto *edit = std::get_if<ComponentEdit>(&operation))
                    {
                        auto &previous = std::get<ComponentEdit>(*found);
                        if (previous.patch && edit->patch) {
                            for (const auto &[name, value] : edit->before->properties) {
                                previous.before->properties.try_emplace(name, value);
                            }
                            for (const auto &[name, value] : edit->after->properties) {
                                previous.after->properties[name] = value;
                            }
                        } else { previous.after = edit->after; }
                    }
                    else { std::get<ParentEdit>(*found).after = std::get<ParentEdit>(operation).after; }
                }
                combined->after = serial + 1;
            }
            reserve(past);
            execute(doc, entry, true);
            if (grouping) { start.swap(combined); }
            else { past.push_back(std::move(entry)); future.clear(); }
            current = ++serial;
        }

    public:
        SceneHistory() = default;
        SceneHistory(const SceneHistory &) = delete;
        SceneHistory &operator=(const SceneHistory &) = delete;
        void attach(engine::Scene *scene, engine::AssetStore *store = nullptr)
        { clear(); runtime = scene; assets = store; }
        size_t revision() const { return current; }
        bool canUndo() const { return !past.empty() || bool(start); }
        bool canRedo() const { return !future.empty(); }
        const engine::EntityDescription *lookup(engine::SceneDocument &doc, engine::EntityId id)
        {
            bind(doc);
            const auto found = index.find(id);
            return found == index.end() ? nullptr : &doc.entities[found->second];
        }
        void clear()
        {
            past.clear(); future.clear(); start.reset(); index.clear(); owner = nullptr;
            grouping = false; current = serial = 0;
        }
        void begin(engine::SceneDocument &doc) { bind(doc); grouping = true; }
        void commit(const engine::SceneDocument &doc)
        {
            if (owner && owner != &doc) { throw std::runtime_error("History belongs to another scene"); }
            if (start)
            {
                for (auto &operation : start->operations) {
                    auto *edit = std::get_if<ComponentEdit>(&operation);
                    if (!edit || !edit->patch) { continue; }
                    auto &before = edit->before->properties;
                    auto &after = edit->after->properties;
                    for (auto it = before.begin(); it != before.end();) {
                        if (it->second == after.at(it->first)) {
                            after.erase(it->first);
                            it = before.erase(it);
                        } else { ++it; }
                    }
                }
                std::erase_if(start->operations, empty);
                if (!start->operations.empty())
                { past.push_back(std::move(*start)); future.clear(); }
                else { current = start->before; }
            }
            start.reset(); grouping = false;
        }
        void addComponent(engine::SceneDocument &doc, engine::EntityId id, const engine::ComponentDescription &component)
        {
            engine::validate(component);
            if (object(doc, id).components.contains(component.type)) { throw std::runtime_error("Component already exists"); }
            record(doc, Entry{{ComponentEdit{id, {}, component}}}, true);
        }
        void removeComponent(engine::SceneDocument &doc, engine::EntityId id, const std::string &type)
        { record(doc, Entry{{ComponentEdit{id, object(doc, id).components.at(type), {}}}}, true); }
        void setComponent(engine::SceneDocument &doc, engine::EntityId id, const engine::ComponentDescription &component)
        {
            edit(doc, [&](auto &snapshot) {
                snapshot.entities.at(index.at(id)).components.at(component.type) = component;
            });
        }
        void reparent(engine::SceneDocument &doc, engine::EntityId id, engine::EntityId parent)
        {
            const auto before = object(doc, id).parent;
            std::set<engine::EntityId> visited{id};
            for (auto ancestor = parent; ancestor; ancestor = object(doc, ancestor).parent)
            { if (!visited.insert(ancestor).second) { throw std::runtime_error("Hierarchy cycle"); } }
            record(doc, Entry{{ParentEdit{id, before, parent}}}, true);
        }
        // Edit a temporary snapshot; only changed properties enter the history.
        template<class Edit>
        void edit(engine::SceneDocument &doc, Edit &&change)
        {
            bind(doc);
            auto snapshot = doc;
            change(snapshot);
            if (snapshot.entities.size() != doc.entities.size()) {
                throw std::runtime_error("Use entity operations for structural edits");
            }
            Entry entry;
            for (const auto &item : snapshot.entities) {
                const auto &before = object(doc, item.id);
                if (item.parent != before.parent || item.components.size() != before.components.size()) {
                    throw std::runtime_error("Use structural operations for hierarchy or component changes");
                }
                for (const auto &[type, component] : item.components) {
                    const auto &old = before.components.at(type);
                    if (old == component) { continue; }
                    engine::validate(component);
                    if (component.type != type || component.version != old.version) {
                        throw std::runtime_error("Property edits cannot change component type or version");
                    }
                    auto from = old, to = component;
                    for (const auto &[name, value] : old.properties) {
                        if (component.properties.at(name) == value) {
                            from.properties.erase(name);
                            to.properties.erase(name);
                        }
                    }
                    entry.operations.emplace_back(ComponentEdit{item.id, std::move(from), std::move(to), true});
                }
            }
            record(doc, std::move(entry));
        }
        void createEntities(engine::SceneDocument &doc, const std::vector<engine::EntityDescription> &objects)
        {
            bind(doc);
            Entry entry;
            std::map<engine::EntityId, size_t> pending;
            for (size_t i = 0; i < objects.size(); ++i)
            {
                if (!objects[i].id || index.contains(objects[i].id) || !pending.emplace(objects[i].id, i).second)
                { throw std::runtime_error("Duplicate entity ID"); }
            }
            std::set<engine::EntityId> created;
            while (!pending.empty())
            {
                const auto ready = std::ranges::find_if(pending, [&](const auto &item) {
                    const auto parent = objects[item.second].parent;
                    return !parent || index.contains(parent) || created.contains(parent);
                });
                if (ready == pending.end()) { throw std::runtime_error("Missing parent or hierarchy cycle"); }
                entry.operations.emplace_back(EntityEdit{objects[ready->second], doc.entities.size() + ready->second, true});
                created.insert(ready->first);
                pending.erase(ready);
            }
            record(doc, std::move(entry), true);
        }
        void removeEntities(engine::SceneDocument &doc, const std::vector<engine::EntityId> &ids)
        {
            bind(doc);
            const std::set<engine::EntityId> removed(ids.begin(), ids.end());
            if (removed.size() != ids.size()) { throw std::runtime_error("Duplicate entity removal"); }
            Entry entry;
            std::map<engine::EntityId, size_t> depth;
            for (const auto id : ids)
            {
                const auto &item = object(doc, id);
                size_t level = 0;
                for (auto parent = item.parent; parent; parent = object(doc, parent).parent) { ++level; }
                depth.emplace(id, level);
                entry.operations.emplace_back(EntityEdit{item, index.at(id), false});
            }
            for (const auto &item : doc.entities)
            {
                if (removed.contains(item.parent) && !removed.contains(item.id))
                { throw std::runtime_error("Remove children before their parent"); }
            }
            std::ranges::stable_sort(entry.operations, [&](const auto &a, const auto &b) {
                return depth.at(std::get<EntityEdit>(a).object.id) > depth.at(std::get<EntityEdit>(b).object.id);
            });
            record(doc, std::move(entry), true);
        }
        void travel(engine::SceneDocument &doc, bool redo)
        {
            bind(doc); commit(doc);
            auto &source = redo ? future : past;
            auto &destination = redo ? past : future;
            if (source.empty()) { return; }
            reserve(destination);
            execute(doc, source.back(), redo);
            current = redo ? source.back().after : source.back().before;
            destination.push_back(std::move(source.back())); source.pop_back();
        }
        void undo(engine::SceneDocument &doc) { travel(doc, false); }
        void redo(engine::SceneDocument &doc) { travel(doc, true); }
    };
}
