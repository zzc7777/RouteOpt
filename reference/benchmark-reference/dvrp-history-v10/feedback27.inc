// Quoted graph readout. The encoder and list of mothers are immutable
// after startup; only the current permitted LP vector changes per query.
namespace Rewrite27 {
thread_local std::string response;
thread_local float input[Width*8];
thread_local std::ofstream logOrders,logActions,logY;
void resetStage();
void configure(){
    response=option("HP_RESPOND27");
    if(response.empty())return;
    const bool manual=response=="manual";
    ensure((manual||response=="react"||response=="lock")&&policy==(manual?"rule":"direct"),
           "invalid pricing response");
    if(!manual){
        std::ifstream file(option("HP_PRESSURE27"));std::string line;
        ensure(std::getline(file,line)&&line=="PRICED27 8 16","price decoder header");
        for(auto& x:input)ensure((file>>x)&&std::isfinite(x),"bad price coefficients");
        ensure(!(file>>line)&&file.eof(),"trailing pressure values");
    }else ensure(option("HP_PRESSURE27").empty(),"unrequested network");
}
} // namespace Rewrite27
