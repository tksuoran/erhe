#include "erhe_task/parallel_batch.hpp"
#include "erhe_task/task.hpp"

#include "erhe_profile/profile.hpp"

#include <utility>

namespace erhe::task {

Parallel_batch::Parallel_batch() = default;

Parallel_batch::~Parallel_batch() noexcept = default;

void Parallel_batch::add(std::function<void()> build, std::function<void()> finish)
{
    m_entries.push_back(Entry{.build = std::move(build), .finish = std::move(finish)});
}

void Parallel_batch::run(tf::Executor& executor, const std::source_location location)
{
    ERHE_PROFILE_FUNCTION();

    // Entries added by a finish go to the next run.
    std::vector<Entry> entries = std::move(m_entries);
    m_entries.clear();
    for_each_index(
        executor,
        entries.size(),
        [&entries](const std::size_t index) -> void {
            if (entries[index].build) {
                entries[index].build();
            }
        },
        location
    );
    finish(entries);
}

void Parallel_batch::run_on_calling_thread()
{
    ERHE_PROFILE_FUNCTION();

    std::vector<Entry> entries = std::move(m_entries);
    m_entries.clear();
    for (Entry& entry : entries) {
        if (entry.build) {
            entry.build();
        }
    }
    finish(entries);
}

void Parallel_batch::finish(std::vector<Entry>& entries)
{
    for (Entry& entry : entries) {
        if (entry.finish) {
            entry.finish();
        }
    }
}

auto Parallel_batch::size() const -> std::size_t
{
    return m_entries.size();
}

} // namespace erhe::task
