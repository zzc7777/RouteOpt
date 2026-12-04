/*
 * Copyright (c) 2025 Zhengzhong (Ricky) You.
 * All rights reserved.
 * Software: RouteOpt
 * License: GPL-3.0
 */

#include "solver.hpp"
#include <stdexcept>
#include <string>
#include <vector>

namespace RouteOpt {
#if SOLVER_TYPE == 0
    // Copied from the RouteOpt Gurobi adapter, then adapted for DVRP's
    // synchronous E/L/G interface and explicit LP/MIP proof boundary.
    namespace {
        char nativeSense(char sense) {
            switch (sense) {
                case 'E': return GRB_EQUAL;
                case 'L': return GRB_LESS_EQUAL;
                case 'G': return GRB_GREATER_EQUAL;
                default: return sense;
            }
        }
        std::vector<char> nativeSenses(int count, const char* senses) {
            std::vector<char> result(count);
            for (int i = 0; i < count; ++i) result[i] = nativeSense(senses[i]);
            return result;
        }
        int neutralBasis(int status) {
            switch (status) {
                case GRB_BASIC: return SolverBasic;
                case GRB_NONBASIC_LOWER: return SolverAtLower;
                case GRB_NONBASIC_UPPER: return SolverAtUpper;
                case GRB_SUPERBASIC: return SolverFree;
                default: throw std::runtime_error("unknown Gurobi basis status");
            }
        }
        int nativeBasis(int status) {
            switch (status) {
                case SolverBasic: return GRB_BASIC;
                case SolverAtLower: return GRB_NONBASIC_LOWER;
                case SolverAtUpper: return GRB_NONBASIC_UPPER;
                case SolverFree: return GRB_SUPERBASIC;
                default: throw std::runtime_error("unknown neutral basis status");
            }
        }
    }

    const char* Solver::backendName() noexcept { return "Gurobi"; }

    SolverStatusInfo Solver::classifyStatus(int status, bool mip) {
        switch (status) {
            case GRB_OPTIMAL: return {SolverTermination::Optimal, true};
            case GRB_INFEASIBLE: return {SolverTermination::Infeasible, false};
            case GRB_TIME_LIMIT: return {SolverTermination::TimeLimit, false};
            case GRB_ITERATION_LIMIT:
            case GRB_NODE_LIMIT:
            case GRB_WORK_LIMIT:
            case GRB_MEM_LIMIT: return {SolverTermination::ResourceLimit, false};
            case GRB_SOLUTION_LIMIT:
            case GRB_SUBOPTIMAL:
            case GRB_USER_OBJ_LIMIT:
                return {mip ? SolverTermination::Feasible : SolverTermination::Error, false};
            default: return {SolverTermination::Error, false};
        }
    }

    int Solver::getStatusInfo(bool mip, SolverStatusInfo* value) const {
        int raw{};
        const int code = getStatus(&raw);
        if (code) return code;
        *value = classifyStatus(raw, mip);
        int isMip{};
        const int typeCode = GRBgetintattr(model, GRB_INT_ATTR_IS_MIP, &isMip);
        if (typeCode) return typeCode;
        if (mip != (isMip != 0)) {
            // Gurobi reuses status 2 for LP and MIP. A wrong-kind query must
            // not turn an LP optimum into an integer optimality certificate.
            *value = {SolverTermination::Error, false};
            return 0;
        }
        // TIME_LIMIT, NODE_LIMIT, etc. are identical with/without an incumbent.
        // Only accepted optimize statuses may expose a proposal; it is audited
        // independently before becoming a DVRP integer witness.
        if (mip) {
            switch (raw) {
                case GRB_OPTIMAL: case GRB_TIME_LIMIT: case GRB_ITERATION_LIMIT:
                case GRB_NODE_LIMIT: case GRB_WORK_LIMIT: case GRB_MEM_LIMIT:
                case GRB_SOLUTION_LIMIT: case GRB_SUBOPTIMAL: case GRB_USER_OBJ_LIMIT:
                case GRB_INTERRUPTED: case GRB_NUMERIC: {
                    int count{};
                    const int countCode = getSolCount(&count);
                    if (countCode) return countCode;
                    value->hasPrimal = count > 0;
                    break;
                }
                default: value->hasPrimal = false;
            }
        }
        return 0;
    }

    int Solver::getMipBestBound(double* value) const {
        return GRBgetdblattr(model, GRB_DBL_ATTR_OBJBOUND, value);
    }
    int Solver::setEnvMIPAbsGap(double value) {
        return GRBsetdblparam(model ? GRBgetenv(model) : env, "MIPGapAbs", value);
    }
    int Solver::getVTypeArray(int first, int len, char* values) const {
        // The public adapter has the synchronous query semantics used by CPLEX.
        const int code = GRBupdatemodel(model);
        return code ? code : GRBgetcharattrarray(model, GRB_CHAR_ATTR_VTYPE, first, len, values);
    }
    int Solver::getIterationCount(double* value) const {
        return GRBgetdblattr(model, GRB_DBL_ATTR_ITERCOUNT, value);
    }
    int Solver::isContinuousLp(bool* value) const {
        int mip{}, qp{}, qcp{};
        int code = GRBgetintattr(model, GRB_INT_ATTR_IS_MIP, &mip);
        if (!code) code = GRBgetintattr(model, GRB_INT_ATTR_IS_QP, &qp);
        if (!code) code = GRBgetintattr(model, GRB_INT_ATTR_IS_QCP, &qcp);
        *value = !code && !mip && !qp && !qcp;
        return code;
    }
    int Solver::setWallClock() { return 0; } // Gurobi TimeLimit uses wall-clock seconds.
    int Solver::closeEnv() {
        if (env) GRBfreeenv(env);
        env = nullptr;
        return 0; // Gurobi's environment-release API has no error return.
    }
    int Solver::getBasis(int* columns, int* rows, bool* available) const {
        *available = false;
        int nc{}, nr{};
        int code = getNumCol(&nc);
        if (!code) code = getNumRow(&nr);
        if (!code && nc) code = GRBgetintattrarray(model, GRB_INT_ATTR_VBASIS, 0, nc, columns);
        if (!code && nr) code = GRBgetintattrarray(model, GRB_INT_ATTR_CBASIS, 0, nr, rows);
        if (code == GRB_ERROR_DATA_NOT_AVAILABLE) return 0;
        if (code) return code;
        for (int i = 0; i < nc; ++i) columns[i] = neutralBasis(columns[i]);
        for (int i = 0; i < nr; ++i) rows[i] = neutralBasis(rows[i]);
        *available = true;
        return 0;
    }
    int Solver::setBasis(const int* columns, const int* rows) {
        int code = GRBupdatemodel(model);
        int nc{}, nr{};
        if (!code) code = getNumCol(&nc);
        if (!code) code = getNumRow(&nr);
        if (code) return code;
        std::vector<int> c(nc), r(nr);
        for (int i = 0; i < nc; ++i) c[i] = nativeBasis(columns[i]);
        for (int i = 0; i < nr; ++i) r[i] = nativeBasis(rows[i]);
        if (nc) code = GRBsetintattrarray(model, GRB_INT_ATTR_VBASIS, 0, nc, c.data());
        if (!code && nr) code = GRBsetintattrarray(model, GRB_INT_ATTR_CBASIS, 0, nr, r.data());
        return code;
    }


    int Solver::getSlack(int first, int len, double *const values) const {
        auto error = GRBgetdblattrarray(model, "slack", first, len, values);
        return error;
    }

    int Solver::getDual(int first, int len, double *const values) const {
        auto error = GRBgetdblattrarray(model, "pi", first, len, values);
        return error;
    }

    int Solver::getCrossOver(int *const valueP) const {
        return GRBgetintparam(GRBgetenv(model), "Crossover", valueP);
    }

    int Solver::getNumRow(int *const valueP) const {
        auto error = GRBgetintattr(model, "NumConstrs", valueP);
        return error;
    }

    int Solver::getNumCol(int *const valueP) const {
        auto error = GRBgetintattr(model, "NumVars", valueP);
        return error;
    }

    int Solver::getStatus(int *const valueP) const {
        auto error = GRBgetintattr(model, "Status", valueP);
        return error;
    }

    int Solver::delConstraints(int len, int *const cind) {
        auto error = GRBdelconstrs(model, len, cind);
        return error;
    }

    int Solver::reoptimize(int method) const {
        int error;
        int now_method;
        error = getEnvMethod(&now_method);
        if (error) return error;
        if (now_method != method) {
            error = setEnvMethod(method);
            if (error) return error;
        }
        error = GRBoptimize(model);
        if (error) return error;
        if (now_method != method) {
            error = setEnvMethod(now_method);
            if (error) return error;
        }
        return error;
    }

    int Solver::optimize() {
        auto error = GRBoptimize(model);
        return error;
    }

    int Solver::mipOptimize() {
        auto error = GRBoptimize(model);
        return error;
    }

    SOLVERmodel *Solver::copyModel() const {
        const int code = GRBupdatemodel(model);
        if (code) throw std::runtime_error("Gurobi update before clone failed: " + std::to_string(code));
        auto newModel = GRBcopymodel(model);
        if (!newModel) throw std::runtime_error("Gurobi model clone failed");
        return newModel;
    }

    int Solver::freeModel() {
        auto error = GRBfreemodel(model);
        model = nullptr;
        return error;
    }

    int Solver::loadEnv(const char *const logfilename) {
        auto error = GRBloadenv(&env, logfilename);
        return error;
    }

    int Solver::setEnvThreads(int value, bool if_model_free) {
        int error;
        if (if_model_free)
            error = GRBsetintparam(env, "Threads", value);
        else
            error = GRBsetintparam(GRBgetenv(model), "Threads", value);
        return error;
    }

    int Solver::getThreads(int *const valueP) const {
        auto error = GRBgetintparam(GRBgetenv(model), "Threads", valueP);
        return error;
    }

    int Solver::setEnvOutputFlag(int value, bool if_model_free) {
        int error;
        if (if_model_free)
            error = GRBsetintparam(env, "OutputFlag", value);
        else
            error = GRBsetintparam(GRBgetenv(model), "OutputFlag", value);
        return error;
    }

    int Solver::setEnvInfUnbdInfo(int value, bool if_model_free) {
        int error;
        if (if_model_free)
            error = GRBsetintparam(env, "InfUnbdInfo", value);
        else
            error = GRBsetintparam(GRBgetenv(model), "InfUnbdInfo", value);
        return error;
    }

    int Solver::setEnvMIPGap(double value, bool if_model_free) {
        int error;
        if (if_model_free)
            error = GRBsetdblparam(env, "MIPGap", value);
        else
            error = GRBsetdblparam(GRBgetenv(model), "MIPGap", value);
        return error;
    }

    int Solver::setEnvFeasibilityTol(double value, bool if_model_free) {
        int error;
        if (if_model_free)
            error = GRBsetdblparam(env, "FeasibilityTol", value);
        else
            error = GRBsetdblparam(GRBgetenv(model), "FeasibilityTol", value);
        return error;
    }

    int Solver::setEnvIntFeasTol(double value, bool if_model_free) {
        int error;
        if (if_model_free)
            error = GRBsetdblparam(env, "IntFeasTol", value);
        else
            error = GRBsetdblparam(GRBgetenv(model), "IntFeasTol", value);
        return error;
    }

    int Solver::newModel(const char *const Pname, int numvars,
                         double *const obj, double *const lb, double *const ub, char *const vtype,
                         char **const varnames) {
        auto error = GRBnewmodel(env, &model, Pname, numvars, obj, lb, ub, vtype, varnames);
        return error;
    }

    int Solver::addConstraints(int numconstrs, int numnz,
                               int *const cbeg, int *const cind, double *const cval,
                               char *const sense, double *const rhs, char **const constrnames) {
        auto error = GRBaddconstrs(model, numconstrs, numnz, cbeg, cind, cval, nativeSenses(numconstrs, sense).data(), rhs, constrnames);
        return error;
    }

    int Solver::updateModel() {
        auto error = GRBupdatemodel(model);
        return error;
    }

    int Solver::write(const char *filename) const {
        auto error = GRBwrite(model, filename);
        return error;
    }

    int Solver::delVars(int len, int *const ind) {
        auto error = GRBdelvars(model, len, ind);
        return error;
    }

    void Solver::freeEnv() {
        (void)closeEnv();
    }

    int Solver::getObjVal(double *const valueP) const {
        auto error = GRBgetdblattr(model, "ObjVal", valueP);
        return error;
    }

    int Solver::getObj(int first, int len, double *const values) const {
        auto error = GRBgetdblattrarray(model, "Obj", first, len, values);
        return error;
    }

    int Solver::getRhs(int first, int len, double *const values) const {
        auto error = GRBgetdblattrarray(model, "rhs", first, len, values);
        return error;
    }

    int Solver::getX(int first, int len, double *const values) const {
        auto error = GRBgetdblattrarray(model, "X", first, len, values);
        return error;
    }

    void Solver::getSolver(Solver *const solver) {
        model = solver->copyModel();
        env = GRBgetenv(model);
    }

    void Solver::getEnv(Solver *const solver) {
        env = solver->passEnv();
    }

    SOLVERenv *Solver::passEnv() const {
        auto error = env;
        return error;
    }

    int Solver::getRC(int first, int len, double *const values) const {
        auto error = GRBgetdblattrarray(model, "rc", first, len, values);
        return error;
    }

    int Solver::changeObj(int first, int len, double *const values) {
        auto error = GRBsetdblattrarray(model, "Obj", first, len, values);
        return error;
    }

    int Solver::setRhs(int first, int len, char *sense, double *const values) {
        auto error = GRBsetdblattrarray(model, "rhs", first, len, values);
        error += GRBsetcharattrarray(model, "Sense", first, len, nativeSenses(len, sense).data());
        return error;
    }

    int Solver::setRhs(int first, int len, double *const values) {
        auto error = GRBsetdblattrarray(model, "rhs", first, len, values);
        return error;
    }

    int Solver::changeCoeffs(int cnt, int *const cind, int *const vind, double *const val) {
        auto error = GRBchgcoeffs(model, cnt, cind, vind, val);
        return error;
    }

    int Solver::XchangeCoeffs(size_t cnt, int *const cind, int *const vind, double *const val) {
        auto error = GRBXchgcoeffs(model, cnt, cind, vind, val);
        return error;
    }

    int Solver::addConstraint(int numnz, int *const cind, double *const cval, char sense, double rhs,
                              const char *const constrname) {
        auto error = GRBaddconstr(model, numnz, cind, cval, nativeSense(sense), rhs, constrname);
        return error;
    }

    int
    Solver::addVars(int numvars, int numnz, int *const vbeg, int *const vind, double *const vval, double *const obj,
                    double *const lb, double *const ub, char *const vtype, char **const varnames) {
        auto error = GRBaddvars(model, numvars, numnz, vbeg, vind, vval, obj, lb, ub, vtype, varnames);
        return error;
    }

    int
    Solver::addVar(int numnz, int *const vind, double *const vval, double obj, double lb, double ub, char vtype,
                   const char *const varname) {
        return GRBaddvar(model, numnz, vind, vval, obj, lb, ub, vtype, varname);
    }

    int
    Solver::XaddVars(int numvars,
                     size_t numnz,
                     size_t *const vbeg,
                     int *const vind,
                     double *const vval,
                     double *const obj,
                     double *const lb,
                     double *const ub,
                     char *const vtype,
                     char **const varnames) {
        auto error = GRBXaddvars(model, numvars, numnz, vbeg, vind, vval, obj, lb, ub, vtype, varnames);
        return error;
    }

    int Solver::XaddConstraints(int numconstrs, size_t numnz,
                                size_t *const cbeg, int *const cind, double *const cval,
                                char *const sense, double *const rhs, char **const constrnames) {
        auto error = GRBXaddconstrs(model, numconstrs, numnz, cbeg, cind, cval, nativeSenses(numconstrs, sense).data(), rhs, constrnames);
        return error;
    }

    int
    Solver::getConstraints(int *const numnzP,
                           int *const cbeg,
                           int *const cind,
                           double *const cval,
                           int start,
                           int len) const {
        auto error = GRBgetconstrs(model, numnzP, cbeg, cind, cval, start, len);
        return error;
    }

    int
    Solver::getVars(int *const numnzP,
                    int *const vbeg,
                    int *const vind,
                    double *const vval,
                    int start,
                    int len) const {
        return GRBgetvars(model, numnzP, vbeg, vind, vval, start, len);
    }

    int Solver::XgetConstraints(size_t *const numnzP, size_t *const cbeg,
                                int *const cind, double *const cval, int start, int len) const {
        auto error = GRBXgetconstrs(model, numnzP, cbeg, cind, cval, start, len);
        return error;
    }

    int Solver::XgetVars(size_t *const numnzP, size_t *const vbeg, int *const vind, double *const vval,
                         int start, int len) const {
        auto error = GRBXgetvars(model, numnzP, vbeg, vind, vval, start, len);
        return error;
    }

    int Solver::setEnvCrossOver(int value) const {
        return GRBsetintparam(GRBgetenv(model), "Crossover", value);
    }

    int Solver::setEnvCutoff(double value) {
        auto error = GRBsetdblparam(GRBgetenv(model), "Cutoff", value);
        return error;
    }

    int Solver::setVTypeArray(int first, int len, char *const newvalues) {
        auto error = GRBsetcharattrarray(model, "VType", first, len, newvalues);
        return error;
    }

    int Solver::setEnvMethod(int value) const {
        auto error = GRBsetintparam(model ? GRBgetenv(model) : env, "Method", value);
        return error;
    }

    int Solver::getEnvMethod(int *value) const {
        auto error = GRBgetintparam(GRBgetenv(model), "Method", value);
        return error;
    }

    int Solver::setEnvTimeLimit(double value) {
        auto error = GRBsetdblparam(model ? GRBgetenv(model) : env, "TimeLimit", value);
        return error;
    }

    int Solver::setModelSense(int value) {
        auto error = GRBsetintattr(model, "ModelSense", value);
        return error;
    }

    int Solver::setVBasis(int first, int len, int *vbasis) {
        auto error = GRBsetintattrarray(model, "VBasis", first, len, vbasis);
        return error;
    }

    int Solver::setCBasis(int first, int len, int *cbasis) {
        auto error = GRBsetintattrarray(model, "CBasis", first, len, cbasis);
        return error;
    }

    int Solver::getVBasis(int first, int len, int *vbasis) const {
        auto error = GRBgetintattrarray(model, "VBasis", first, len, vbasis);
        return error;
    }

    int Solver::getCBasis(int first, int len, int *cbasis) const {
        auto error = GRBgetintattrarray(model, "CBasis", first, len, cbasis);
        return error;
    }

    int Solver::getSense(int first, int len, char *sense) {
        auto error = GRBgetcharattrarray(model, "Sense", first, len, sense);
        if (!error) for (int i = 0; i < len; ++i) {
            if (sense[i] == GRB_EQUAL) sense[i] = 'E';
            else if (sense[i] == GRB_LESS_EQUAL) sense[i] = 'L';
            else if (sense[i] == GRB_GREATER_EQUAL) sense[i] = 'G';
        }
        return error;
    }

    int Solver::setColLower(int col, double value) {
        return GRBsetdblattrelement(model, GRB_DBL_ATTR_LB, col, value);
    }

    int Solver::setColUpper(int col, double value) {
        return GRBsetdblattrelement(model, GRB_DBL_ATTR_UB, col, value);
    }

    int Solver::getColLower(int col, double *value) const {
        return GRBgetdblattrelement(model, GRB_DBL_ATTR_LB, col, value);
    }

    int Solver::getColUpper(int col, double *value) const {
        return GRBgetdblattrelement(model, GRB_DBL_ATTR_UB, col, value);
    }

    int Solver::removeColLower(int col) {
        return GRBsetdblattrelement(model, GRB_DBL_ATTR_LB, col, -GRB_INFINITY);
    }

    int Solver::removeColUpper(int col) {
        return GRBsetdblattrelement(model, GRB_DBL_ATTR_UB, col, GRB_INFINITY);
    }

    int Solver::getCoeff(int row, int col, double &value) const {
        return GRBgetcoeff(model, row, col, &value);
    }

    int Solver::getSolCount(int *valueP) const {
        return GRBgetintattr(model, "SolCount", valueP);
    }

    int Solver::getObjFromPool(int sol, double *valueP) const {
        auto error = GRBsetintparam(GRBgetenv(model), "SolutionNumber", sol);
        error += GRBgetdblattr(model, "PoolObjVal", valueP);
        return error;
    }

    int Solver::getSolFromPool(int i, int first, int len, double *values) const {
        return GRBgetdblattrarray(model, "Xn", first, len, values);
    }

    int Solver::readModel(const char *filename) {
        return GRBreadmodel(env, filename, &model);
    }
#endif
}
