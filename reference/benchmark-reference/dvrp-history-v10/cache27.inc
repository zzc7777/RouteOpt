namespace Rewrite27 {
struct StageCache {
    std::vector<Mother> saved;
    Graph graph;
    std::vector<Z> hidden;
    std::vector<Y> initial;
    std::vector<int> offers;
    std::map<Key,int> distinct;
    int stage=-1,initialSize=-1;
};
thread_local StageCache memory;
void resetStage(){
    if(!response.empty())memory=StageCache{};
}
} // namespace Rewrite27
