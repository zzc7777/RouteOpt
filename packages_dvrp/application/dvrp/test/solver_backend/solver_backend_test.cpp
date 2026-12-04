/* DVRP backend contract smoke tests. RouteOpt GPL-3.0.
 * These tiny explicit matrices are independent of the route/RMP constructors. */
#include "solver.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace RouteOpt;
namespace {
void check(bool condition,const char* message) { if(!condition)throw std::runtime_error(message); }
void api(int code) { if(code)throw std::runtime_error("solver API error="+std::to_string(code)); }
void close(double a,double b) {check(std::isfinite(a)&&std::abs(a-b)<1e-7,"unexpected objective");}
struct Owner {
    Solver solver{};
    Owner() {solver.env=nullptr;solver.model=nullptr;}
    ~Owner() {if(solver.model)solver.freeModel();if(solver.env)solver.closeEnv();}
    void open() {
        api(solver.loadEnv(nullptr));
        api(solver.setEnvOutputFlag(0,true));api(solver.setEnvThreads(1,true));
        api(solver.setEnvFeasibilityTol(1e-7,true));api(solver.setEnvIntFeasTol(1e-7,true));
        api(solver.setEnvMIPGap(0,true));api(solver.setEnvMIPAbsGap(0));
        // Deliberately set time/method before a model exists.
        api(solver.setEnvTimeLimit(10));api(solver.setEnvMethod(SOLVER_DUAL_SIMPLEX));
        api(solver.setWallClock());
    }
};
void triangle(Solver& s) {
    api(s.newModel("backend_triangle",0,nullptr,nullptr,nullptr,nullptr,nullptr));
    api(s.setModelSense(SOLVER_MIN_SENSE));
    int begins[]{0,0,0};char senses[]{'E','E','E'};double rhs[]{1,1,1};
    api(s.addConstraints(3,0,begins,nullptr,nullptr,senses,rhs,nullptr));
    // Pair columns AB, AC, BC and three singletons, all cost 2.
    int cb[]{0,2,4,6,7,8};int ri[]{0,1,0,2,1,2,0,1,2};
    double values[]{1,1,1,1,1,1,1,1,1},obj[]{2,2,2,2,2,2};
    double lower[]{0,0,0,0,0,0},upper[]{SOLVER_INFINITY,SOLVER_INFINITY,SOLVER_INFINITY,SOLVER_INFINITY,SOLVER_INFINITY,SOLVER_INFINITY};
    api(s.addVars(6,9,cb,ri,values,obj,lower,upper,nullptr,nullptr));
    api(s.updateModel());
}
void optimal(Solver& s,bool mip,double expected) {
    api(mip?s.mipOptimize():s.optimize());
    SolverStatusInfo status;api(s.getStatusInfo(mip,&status));
    check(status.termination==SolverTermination::Optimal&&status.hasPrimal,"expected proven optimum with primal");
    double obj{};api(s.getObjVal(&obj));close(obj,expected);
    if(mip){double bound{};api(s.getMipBestBound(&bound));close(bound,expected);}
}
void lpBasis() {
    Owner owner;owner.open();auto& s=owner.solver;triangle(s);
    bool continuous=false;api(s.isContinuousLp(&continuous));check(continuous,"LP reported discrete");
    char senses[3];api(s.getSense(0,3,senses));check(std::string(senses,3)=="EEE","public row sense contract changed");
    optimal(s,false,3);
    SolverStatusInfo wrongKind;api(s.getStatusInfo(true,&wrongKind));
    check(wrongKind.termination==SolverTermination::Error&&!wrongKind.hasPrimal,"LP optimum treated as integer certificate");
    double dual[3],rc[6],x[6],iters{};api(s.getDual(0,3,dual));api(s.getRC(0,6,rc));api(s.getX(0,6,x));
    api(s.getIterationCount(&iters));check(std::isfinite(iters)&&iters>=0,"invalid iteration count");
    for(double d:dual)close(d,1);
    for(int j=0;j<3;++j){close(x[j],.5);close(rc[j],0);close(rc[j+3],1);}
    int columns[6],rows[3];bool available=false;
    api(s.getBasis(columns,rows,&available));check(available,"simplex basis missing");
    for(int v:columns)check(v>=SolverAtLower&&v<=SolverFree,"basis was not normalized");
    Solver clone{};clone.env=s.env;clone.model=s.copyModel();
    try {
        check(clone.model!=nullptr,"clone absent");
        api(clone.setBasis(columns,rows));optimal(clone,false,3);
        api(clone.setColUpper(0,0));api(clone.updateModel());optimal(clone,false,4);
        optimal(s,false,3); // Independent model; shared environment only.
        api(clone.freeModel());
    }catch(...){if(clone.model)clone.freeModel();throw;}
    api(s.freeModel());check(s.model==nullptr,"model handle not cleared");
    api(s.closeEnv());check(s.env==nullptr,"environment handle not cleared");api(s.closeEnv());
}
void mipAndLimits() {
    Owner owner;owner.open();auto& s=owner.solver;triangle(s);
    char binary[]{'B','B','B','B','B','B'},actual[6];
    for(int j=0;j<6;++j)api(s.setColUpper(j,1));
    api(s.setVTypeArray(0,6,binary));
    api(s.getVTypeArray(0,6,actual)); // Query before explicit update, as the common API permits.
    check(std::string(actual,6)=="BBBBBB","binary types not committed");api(s.updateModel());
    bool continuous=true;api(s.isContinuousLp(&continuous));check(!continuous,"MIP reported continuous");
    optimal(s,true,4);
    // Delete singleton choices: pair-only triangle is LP-feasible but IP-infeasible.
    int ids[]{3,4,5};api(s.delVars(3,ids));api(s.updateModel());api(s.mipOptimize());
    SolverStatusInfo status;api(s.getStatusInfo(true,&status));
    check(status.termination==SolverTermination::Infeasible&&!status.hasPrimal,"IP infeasibility/status mismatch");
    // Limits cannot be interpreted as infeasibility or optimality from a raw code.
#if SOLVER_TYPE == 1
    check(Solver::classifyStatus(CPXMIP_TIME_LIM_FEAS,true).hasPrimal,"CPLEX incumbent status lost");
    check(!Solver::classifyStatus(CPXMIP_TIME_LIM_INFEAS,true).hasPrimal,"CPLEX invented incumbent");
    check(Solver::classifyStatus(CPX_STAT_OPTIMAL,true).termination==SolverTermination::Error,"LP status accepted as MIP");
#else
    check(Solver::classifyStatus(GRB_TIME_LIMIT,true).termination==SolverTermination::TimeLimit,"Gurobi time status lost");
    check(!Solver::classifyStatus(GRB_TIME_LIMIT,true).hasPrimal,"raw Gurobi timeout invented incumbent");
    check(Solver::classifyStatus(GRB_INF_OR_UNBD,true).termination==SolverTermination::Error,"ambiguous Gurobi status proves infeasibility");
#endif
}
void sensesAndFailure() {
    Owner owner;owner.open();auto& s=owner.solver;
    double obj[]{1},lb[]{0},ub[]{SOLVER_INFINITY};
    // CPLEX creates a MIP problem type when a ctype array is supplied, even
    // if every entry is C. Null is the existing common continuous-LP contract.
    api(s.newModel("sense_contract",1,obj,lb,ub,nullptr,nullptr));api(s.setModelSense(SOLVER_MIN_SENSE));
    int idx[]{0};double val[]{1};
    api(s.addConstraint(1,idx,val,'G',2,nullptr));api(s.addConstraint(1,idx,val,'L',5,nullptr));api(s.updateModel());
    optimal(s,false,2);char senses[2];api(s.getSense(0,2,senses));check(std::string(senses,2)=="GL","sense translation failed");
    char equality[]{'E'};double rhs[]{3};api(s.setRhs(0,1,equality,rhs));api(s.updateModel());optimal(s,false,3);
    check(s.setEnvMethod(123456)!=0,"invalid native method did not fail");
    api(s.setEnvMethod(SOLVER_DUAL_SIMPLEX));optimal(s,false,3);
}
}
int main(int argc,char** argv) {
    try {
        check(argc==2,"expected lp_basis, mip, or senses");
        const std::string mode=argv[1];
        if(mode=="lp_basis")lpBasis();else if(mode=="mip")mipAndLimits();else if(mode=="senses")sensesAndFailure();
        else throw std::runtime_error("unknown test case");
        std::cout<<"backend="<<Solver::backendName()<<" case="<<mode<<" passed\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
