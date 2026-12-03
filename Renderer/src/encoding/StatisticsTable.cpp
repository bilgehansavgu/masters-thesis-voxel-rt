#include "thesis/encoding/StatisticsTable.h"

#include <algorithm>
#include <cctype>
#include <stdexcept>

namespace thesis::encoding {

namespace {

void replaceAll(std::string& text, std::string_view from, std::string_view to)
{
    for (std::size_t at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size()))
        text.replace(at, from.size(), to);
}

} // namespace

double StatisticsTable::whole() const
{
    double sum = 0.0;
    for (const Row& row : rows) {
        if (row.total)
            return row.value;
        sum += row.value;
    }
    return sum;
}

std::string statisticsLabel(std::string_view key)
{
    std::string label(key);
    replaceAll(label, "_or_more", "+");
    replaceAll(label, "_to_", "-");
    std::replace(label.begin(), label.end(), '_', ' ');
    if (!label.empty())
        label.front() = static_cast<char>(std::toupper(static_cast<unsigned char>(label.front())));
    return label;
}

std::vector<StatisticsTable> statisticsTables(const nlohmann::json& statistics)
{
    if (statistics.is_null())
        return {};
    if (!statistics.is_object())
        throw std::invalid_argument("statisticsTables: the statistics of an encoding must be a JSON object, not " +
                                    std::string(statistics.type_name()));

    StatisticsTable top;
    std::vector<StatisticsTable> withTotal;
    std::vector<StatisticsTable> others;
    for (const auto& [key, value] : statistics.items()) {
        if (value.is_number()) {
            top.rows.push_back({key, statisticsLabel(key), value.get<double>(), false});
            continue;
        }
        if (!value.is_object() || value.empty())
            continue;
        const bool allNumbers =
            std::all_of(value.begin(), value.end(), [](const nlohmann::json& entry) { return entry.is_number(); });
        if (!allNumbers)
            continue;
        StatisticsTable table;
        table.key = key;
        table.title = statisticsLabel(key);
        bool hasTotal = false;
        for (const auto& [rowKey, rowValue] : value.items()) {
            const bool total = rowKey == "total";
            hasTotal = hasTotal || total;
            table.rows.push_back({rowKey, statisticsLabel(rowKey), rowValue.get<double>(), total});
        }
        // The total goes last, under the parts it sums.
        std::stable_partition(table.rows.begin(), table.rows.end(),
                              [](const StatisticsTable::Row& row) { return !row.total; });
        table.partsOfWhole = hasTotal || key.find("_by_") != std::string::npos;
        (hasTotal ? withTotal : others).push_back(std::move(table));
    }

    std::vector<StatisticsTable> tables;
    if (!top.rows.empty())
        tables.push_back(std::move(top));
    for (StatisticsTable& table : withTotal)
        tables.push_back(std::move(table));
    for (StatisticsTable& table : others)
        tables.push_back(std::move(table));
    return tables;
}

} // namespace thesis::encoding
