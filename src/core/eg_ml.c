#include "eg_ml.h"

#include "eg_ml_model.h"

#include <math.h>

double eg_ml_probability(const eg_ml_features_t *f) {
    if (!f) {
        return 0.0;
    }
    double z = EG_ML_BIAS;
    for (int i = 0; i < EG_ML_NFEAT; i++) {
        z += EG_ML_WEIGHTS[i] * f->v[i];
    }
    if (z < -30.0) {
        z = -30.0;
    } else if (z > 30.0) {
        z = 30.0;
    }
    return 1.0 / (1.0 + exp(-z));
}

const char *eg_ml_model_name(void) {
    return EG_ML_MODEL_NAME;
}

const char *eg_ml_model_trained(void) {
    return EG_ML_MODEL_DATE;
}
