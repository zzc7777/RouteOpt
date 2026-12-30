// DP18 offline-trained bipartite route / coverage-row attention.
// Include in the experiment namespace after the STL headers. Model files are
// immutable during a process. IDs are used only to group routes by shared rows.
namespace Net18 {
constexpr int width = 16, heads = 2, perHead = width / heads;
constexpr int joined = width * 2 + heads;
using Hidden = std::array<float, width>;
using Pair = std::array<float, heads>;

struct Model {
    int dim{};
    std::vector<float> mean, scale;
    std::vector<Hidden> input;
    Hidden ib{}, output{}, ub{};
    std::array<Hidden, heads> query{};
    std::array<Hidden, joined> update{};
    float bias{};
};

inline Model read(const std::string& path) {
    std::ifstream in(path);
    Model m;
    std::string magic;
    if (!(in >> magic >> m.dim) || magic != "DP18A" || m.dim < 1 || m.dim > 1024)
        throw std::runtime_error("Net18 invalid model header: " + path);
    auto next = [&]() {
        float x;
        if (!(in >> x) || !std::isfinite(x))
            throw std::runtime_error("Net18 invalid weights: " + path);
        return x;
    };
    m.mean.resize(m.dim);
    m.scale.resize(m.dim);
    m.input.resize(m.dim);
    auto fill = [&](auto& a){ for (auto& x : a) x = next(); };
    fill(m.mean); fill(m.scale);
    // Torch matrices stored output-major; transform once for SIMD-friendly dot products.
    for (int k = 0; k < width; ++k) for (auto& col : m.input) col[k] = next();
    fill(m.ib);
    for (auto& q : m.query) fill(q);
    for (int k = 0; k < width; ++k) for (auto& col : m.update) col[k] = next();
    fill(m.ub); fill(m.output); m.bias = next();
    if (in >> magic) throw std::runtime_error("Net18 trailing weights: " + path);
    return m;
}

inline const Model& load(const std::string& path) {
    static thread_local std::map<std::string, Model> cache;
    auto it = cache.find(path);
    if (it == cache.end()) it = cache.emplace(path, read(path)).first;
    return it->second;
}

inline std::vector<double> score(const Model& m, const std::vector<std::vector<float>>& x,
                                 const std::vector<std::vector<int>>& rows) {
    const auto n = x.size();
    if (n != rows.size()) throw std::runtime_error("Net18 row count mismatch");
    struct Bucket {
        std::array<double, heads> sum{};
        std::array<double, width> value{};
    };
    std::map<int, Bucket> graph;
    std::vector<Bucket*> edges;
    edges.reserve(n * 6);
    std::vector<Hidden> h(n);
    std::vector<Pair> w(n);
    for (size_t i = 0; i < n; ++i) {
        if (rows[i].empty() || x[i].size() != static_cast<size_t>(m.dim))
            throw std::runtime_error("Net18 feature or incidence mismatch");
        auto& z = h[i];
        z = m.ib;
        for (int k = 0; k < m.dim; ++k) {
            const float a = (x[i][k] - m.mean[k]) * m.scale[k];
            if (!std::isfinite(a)) throw std::runtime_error("Net18 nonfinite input");
            const float v = (std::max)(-6.f, (std::min)(a, 6.f));
            for (int j = 0; j < width; ++j) z[j] += v * m.input[k][j];
        }
        for (auto& a : z) a = (std::max)(0.f, a);
        for (int b = 0; b < heads; ++b) {
            float a = 0.f;
            for (int j = 0; j < width; ++j) a += z[j] * m.query[b][j];
            w[i][b] = std::exp((std::max)(-8.f, (std::min)(a, 8.f)));
        }
        for (int id : rows[i]) {
            auto& dst = graph[id];
            edges.push_back(&dst);
            for (int b = 0; b < heads; ++b) dst.sum[b] += w[i][b];
            for (int j = 0; j < width; ++j) dst.value[j] += w[i][j / perHead] * z[j];
        }
    }
    for (auto& item : graph) {
        auto& dst = item.second;
        for (auto& den : dst.sum) den = 1. / den;
        for (int j = 0; j < width; ++j) dst.value[j] *= dst.sum[j / perHead];
    }
    size_t index = 0;
    std::vector<double> scores(n);
    for (size_t i = 0; i < n; ++i) {
        const auto count = rows[i].size();
        const double inv = 1. / static_cast<double>(count);
        Bucket context;
        for (size_t t = 0; t < count; ++t) {
            auto& v = *edges[index++];
            for (int j = 0; j < width; ++j) context.value[j] += v.value[j];
            for (int b = 0; b < heads; ++b) context.sum[b] += v.sum[b];
        }
        std::array<float, joined> a;
        for (int j = 0; j < width; ++j) {
            a[j] = h[i][j];
            a[j + width] = static_cast<float>(context.value[j] * inv);
        }
        for (int b = 0; b < heads; ++b)
            a[2 * width + b] = static_cast<float>(std::log(1.e-6 + context.sum[b] * inv * w[i][b]));
        Hidden u = m.ub;
        for (int k = 0; k < joined; ++k)
            for (int j = 0; j < width; ++j) u[j] += m.update[k][j] * a[k];
        float s = m.bias;
        for (int j = 0; j < width; ++j) s += m.output[j] * (h[i][j] + (std::max)(0.f, u[j]));
        if (!std::isfinite(s)) throw std::runtime_error("Net18 nonfinite prediction");
        scores[i] = s;
    }
    return scores;
}
} // namespace Net18
