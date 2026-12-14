#include "texture_graph/bake_schedule.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <queue>
#include <tuple>
#include <unordered_set>
#include <utility>

namespace editor {

namespace {

constexpr std::size_t c_no_parent = std::numeric_limits<std::size_t>::max();

using Pass_set = std::vector<std::uint64_t>; // one bit per pass

class Pass_set_hash
{
public:
    [[nodiscard]] auto operator()(const Pass_set& set) const -> std::size_t
    {
        std::uint64_t hash = 0xcbf29ce484222325ull;
        for (const std::uint64_t word : set) {
            hash = (hash ^ word) * 0x100000001b3ull;
            hash ^= (hash >> 29);
        }
        return static_cast<std::size_t>(hash);
    }
};

[[nodiscard]] auto contains(const Pass_set& set, const std::size_t pass) -> bool
{
    return (set[pass / 64] & (std::uint64_t{1} << (pass % 64))) != 0;
}

void insert(Pass_set& set, const std::size_t pass)
{
    set[pass / 64] |= (std::uint64_t{1} << (pass % 64));
}

class State
{
public:
    Pass_set                 done;
    std::size_t              done_count{0};
    std::size_t              live      {0}; // bytes after the last pass
    std::size_t              peak      {0};
    std::size_t              parent    {c_no_parent};
    std::vector<std::size_t> steps; // the passes run since the parent
};

class Step_cost
{
public:
    std::size_t transient{0}; // live bytes while the pass runs
    std::size_t after    {0};
};

class Scheduler
{
public:
    Scheduler(const std::span<const Bake_schedule_resource> resources, const std::span<const Bake_schedule_pass> passes)
        : m_resources {resources}
        , m_passes    {passes}
        , m_word_count{(passes.size() + 63) / 64}
        , m_needs     (passes.size(), Pass_set(m_word_count, 0))
        , m_readers   (resources.size(), Pass_set(m_word_count, 0))
    {
        std::vector<std::size_t> writer(resources.size(), c_no_parent);
        for (std::size_t p = 0; p < passes.size(); ++p) {
            for (const std::size_t r : passes[p].writes) {
                writer[r] = p;
            }
            for (const std::size_t r : passes[p].reads) {
                insert(m_readers[r], p);
            }
        }
        for (std::size_t p = 0; p < passes.size(); ++p) {
            for (const std::size_t r : passes[p].reads) {
                if (writer[r] != c_no_parent) {
                    insert(m_needs[p], writer[r]);
                }
            }
        }
    }

    [[nodiscard]] auto run(const std::size_t state_limit) -> Bake_schedule
    {
        // Every pass needs what it reads and writes at once; what is kept is there at the end.
        std::size_t lowest = 0;
        std::size_t kept   = 0;
        for (const Bake_schedule_resource& resource : m_resources) {
            kept += resource.keep ? resource.byte_count : 0u;
        }
        for (const Bake_schedule_pass& pass : m_passes) {
            std::size_t byte_count = pass.scratch_byte_count;
            for (const std::size_t r : pass.reads) {
                byte_count += m_resources[r].byte_count;
            }
            for (const std::size_t r : pass.writes) {
                byte_count += m_resources[r].byte_count;
            }
            lowest = std::max(lowest, byte_count);
        }
        lowest = std::max(lowest, kept);

        if (search(std::numeric_limits<std::size_t>::max(), state_limit) != Search_result::found) {
            return {}; // cyclic
        }
        // Bisection on the limit. below: no order was found there; proven: there is none.
        std::size_t below  = lowest;
        std::size_t proven = lowest;
        while (below < m_best.peak_byte_count) {
            const std::size_t   limit  = below + ((m_best.peak_byte_count - below) / 2); // below the best peak
            const Search_result result = search(limit, state_limit);
            if (result == Search_result::found) {
                continue; // the best peak is at most limit
            }
            below = limit + 1;
            if ((result == Search_result::none) && (proven <= limit)) {
                proven = limit + 1;
            }
        }
        m_best.lower_bound = std::min(proven, m_best.peak_byte_count);
        return std::move(m_best);
    }

private:
    enum class Search_result : unsigned int
    {
        found   = 0, // m_best has a peak of at most the limit
        none    = 1, // no order has one
        unknown = 2  // the search was cut short
    };

    // Looks for an order that stays within limit, the most advanced set of finished passes first.
    [[nodiscard]] auto search(const std::size_t limit, const std::size_t state_limit) -> Search_result
    {
        m_states.clear();
        State start{.done = Pass_set(m_word_count, 0), .steps = {}};
        run_free_passes(start, limit);
        m_states.push_back(std::move(start));

        using Entry = std::tuple<std::size_t, std::size_t, std::size_t>; // passes left, live bytes, state
        std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> queue;
        std::unordered_set<Pass_set, Pass_set_hash>                         seen; // the live bytes follow from the set
        seen.insert(m_states.front().done);
        queue.emplace(m_passes.size() - m_states.front().done_count, m_states.front().live, 0);
        std::size_t expanded = 0;
        while (!queue.empty()) {
            const std::size_t index = std::get<2>(queue.top());
            queue.pop();
            if (m_states[index].done_count == m_passes.size()) {
                take(index);
                return Search_result::found;
            }
            if (++expanded > state_limit) {
                return Search_result::unknown;
            }
            for (std::size_t p = 0; p < m_passes.size(); ++p) {
                if (!is_ready(m_states[index].done, p) || (get_cost(m_states[index], p).transient > limit)) {
                    continue;
                }
                State next = m_states[index];
                next.parent = index;
                next.steps.clear();
                run_pass(next, p);
                run_free_passes(next, limit);
                if (seen.insert(next.done).second) {
                    queue.emplace(m_passes.size() - next.done_count, next.live, m_states.size());
                    m_states.push_back(std::move(next));
                }
            }
        }
        return Search_result::none;
    }

    [[nodiscard]] auto is_ready(const Pass_set& done, const std::size_t pass) const -> bool
    {
        if (contains(done, pass)) {
            return false;
        }
        for (std::size_t w = 0; w < m_word_count; ++w) {
            if ((m_needs[pass][w] & ~done[w]) != 0) {
                return false;
            }
        }
        return true;
    }

    // Whether a pass other than pass, outside done, reads the resource.
    [[nodiscard]] auto has_other_reader(const Pass_set& done, const std::size_t resource, const std::size_t pass) const -> bool
    {
        for (std::size_t w = 0; w < m_word_count; ++w) {
            std::uint64_t left = m_readers[resource][w] & ~done[w];
            if (w == (pass / 64)) {
                left &= ~(std::uint64_t{1} << (pass % 64));
            }
            if (left != 0) {
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] auto get_cost(const State& state, const std::size_t pass) const -> Step_cost
    {
        Step_cost cost{.transient = state.live + m_passes[pass].scratch_byte_count, .after = state.live};
        for (const std::size_t r : m_passes[pass].writes) {
            cost.transient += m_resources[r].byte_count;
            if (m_resources[r].keep || has_other_reader(state.done, r, pass)) {
                cost.after += m_resources[r].byte_count;
            }
        }
        for (const std::size_t r : m_passes[pass].reads) {
            if (!m_resources[r].keep && !has_other_reader(state.done, r, pass)) {
                cost.after -= m_resources[r].byte_count;
            }
        }
        return cost;
    }

    void run_pass(State& state, const std::size_t pass) const
    {
        const Step_cost cost = get_cost(state, pass);
        state.peak = std::max(state.peak, cost.transient);
        state.live = cost.after;
        insert(state.done, pass);
        ++state.done_count;
        state.steps.push_back(pass);
    }

    // A pass that fits under the limit and leaves no more live than before is right here in some order within it:
    // moving it to the front of a completion raises no later step.
    void run_free_passes(State& state, const std::size_t limit) const
    {
        bool any = true;
        while (any) {
            any = false;
            for (std::size_t p = 0; p < m_passes.size(); ++p) {
                if (!is_ready(state.done, p)) {
                    continue;
                }
                const Step_cost cost = get_cost(state, p);
                if ((cost.transient <= limit) && (cost.after <= state.live)) {
                    run_pass(state, p);
                    any = true;
                }
            }
        }
    }

    void take(std::size_t index)
    {
        m_best.peak_byte_count = m_states[index].peak;
        m_best.order.clear();
        for (; index != c_no_parent; index = m_states[index].parent) {
            m_best.order.insert(m_best.order.end(), m_states[index].steps.rbegin(), m_states[index].steps.rend());
        }
        std::reverse(m_best.order.begin(), m_best.order.end());
    }

    std::span<const Bake_schedule_resource> m_resources;
    std::span<const Bake_schedule_pass>     m_passes;
    std::size_t                             m_word_count;
    std::vector<Pass_set>                   m_needs;   // by pass: the writers of what it reads
    std::vector<Pass_set>                   m_readers; // by resource
    std::vector<State>                      m_states;
    Bake_schedule                           m_best;
};

} // anonymous namespace

auto make_bake_schedule(
    const std::span<const Bake_schedule_resource> resources,
    const std::span<const Bake_schedule_pass>     passes,
    const std::size_t                             state_limit
) -> Bake_schedule
{
    if (passes.empty()) {
        return {};
    }
    return Scheduler{resources, passes}.run(state_limit);
}

} // namespace editor
