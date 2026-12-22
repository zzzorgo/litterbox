#ifndef LitterboxSessionClassifier
#define LitterboxSessionClassifier

#include "initState.h"
#include "initTime.h"
#include "initWeight.h"

enum SessionClassification {
    SessionUncertain = 0,
    SessionPee = 1,
    SessionPoo = 2,
};

#define MAX_LOGICAL_VISITS_PER_SESSION 16
#define SOFT_STABLE_WINDOW_MIN_DURATION_MS 18000
#define UNSTABLE_GAP_JOIN_THRESHOLD_MS 2700

struct SessionClassificationResult {
    UnixTimeMs startTime;
    UnixTimeMs endTime;
    SessionClassification classification;
    long movementScore;
    unsigned long movementSampleCount;
};

struct SessionClassificationResults {
    SessionClassificationResult visits[MAX_LOGICAL_VISITS_PER_SESSION];
    unsigned int count;
};

void startSessionClassification(UnixTimeMs startTime);
void updateSessionClassificationState(
    LitterBoxState litterBoxState,
    UnixTimeMs stateChangeTime
);
void addSessionClassificationSample(
    const long sensorValues[SENSOR_AMOUNT],
    LitterBoxState litterBoxState
);
SessionClassificationResults finishSessionClassification(UnixTimeMs endTime);
void cancelSessionClassification();

#endif
