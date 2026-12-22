#include "sessionClassifier.h"

// These values are in the scale's current units. The thresholds were selected
// from 51 manually labelled October/November 2026 sessions. A median is used
// because occasional large sensor deviations distorted the arithmetic mean.
#define SENSOR_MOVEMENT_NOISE_FLOOR 10
#define PEE_MOVEMENT_SCORE_THRESHOLD 100
#define POO_MOVEMENT_SCORE_THRESHOLD 125
#define MIN_MOVEMENT_SAMPLE_COUNT 50
#define MOVEMENT_HISTOGRAM_BUCKET_WIDTH 5
#define MOVEMENT_HISTOGRAM_BUCKET_COUNT 128

struct MovementAccumulator {
    unsigned long sampleCount;
    unsigned short histogram[MOVEMENT_HISTOGRAM_BUCKET_COUNT];
};

struct SessionClassifierState {
    bool active;
    bool hasPreviousValues;
    bool windowActive;
    UnixTimeMs sessionStartTime;
    UnixTimeMs windowStartTime;
    UnixTimeMs unstableGapStartTime;
    LitterBoxState previousLitterBoxState;
    long previousSensorValues[SENSOR_AMOUNT];
    MovementAccumulator entireSession;
    MovementAccumulator currentWindow;
    SessionClassificationResults qualifyingWindows;
};

SessionClassifierState classifierState = {};

void resetAccumulator(MovementAccumulator &accumulator)
{
    accumulator.sampleCount = 0;
    for (int i = 0; i < MOVEMENT_HISTOGRAM_BUCKET_COUNT; i++)
    {
        accumulator.histogram[i] = 0;
    }
}

void addMovementSample(MovementAccumulator &accumulator, long movement)
{
    int bucket = movement / MOVEMENT_HISTOGRAM_BUCKET_WIDTH;
    if (bucket >= MOVEMENT_HISTOGRAM_BUCKET_COUNT)
    {
        bucket = MOVEMENT_HISTOGRAM_BUCKET_COUNT - 1;
    }

    accumulator.histogram[bucket]++;
    accumulator.sampleCount++;
}

SessionClassificationResult classifyAccumulator(
    const MovementAccumulator &accumulator,
    UnixTimeMs startTime,
    UnixTimeMs endTime
)
{
    SessionClassificationResult result = {
        .startTime = startTime,
        .endTime = endTime,
        .classification = SessionUncertain,
        .movementScore = 0,
        .movementSampleCount = accumulator.sampleCount,
    };

    if (accumulator.sampleCount > 0)
    {
        unsigned long medianPosition = (accumulator.sampleCount - 1) / 2;
        unsigned long samplesSeen = 0;

        for (int bucket = 0; bucket < MOVEMENT_HISTOGRAM_BUCKET_COUNT; bucket++)
        {
            samplesSeen += accumulator.histogram[bucket];
            if (samplesSeen > medianPosition)
            {
                result.movementScore = bucket * MOVEMENT_HISTOGRAM_BUCKET_WIDTH;
                break;
            }
        }
    }

    if (accumulator.sampleCount >= MIN_MOVEMENT_SAMPLE_COUNT)
    {
        if (result.movementScore <= PEE_MOVEMENT_SCORE_THRESHOLD)
        {
            result.classification = SessionPee;
        }
        else if (result.movementScore >= POO_MOVEMENT_SCORE_THRESHOLD)
        {
            result.classification = SessionPoo;
        }
    }

    return result;
}

void startWindow(UnixTimeMs startTime)
{
    classifierState.windowActive = true;
    classifierState.windowStartTime = startTime;
    classifierState.unstableGapStartTime = 0;
    resetAccumulator(classifierState.currentWindow);
}

void finishWindow(UnixTimeMs endTime)
{
    if (!classifierState.windowActive)
    {
        return;
    }

    UnixTimeMs duration = endTime - classifierState.windowStartTime;
    if (
        duration >= SOFT_STABLE_WINDOW_MIN_DURATION_MS &&
        classifierState.qualifyingWindows.count < MAX_LOGICAL_VISITS_PER_SESSION
    )
    {
        unsigned int resultIndex = classifierState.qualifyingWindows.count;
        classifierState.qualifyingWindows.visits[resultIndex] = classifyAccumulator(
            classifierState.currentWindow,
            classifierState.windowStartTime,
            endTime
        );
        classifierState.qualifyingWindows.count++;
    }

    classifierState.windowActive = false;
    classifierState.windowStartTime = 0;
    classifierState.unstableGapStartTime = 0;
    resetAccumulator(classifierState.currentWindow);
}

void startSessionClassification(UnixTimeMs startTime)
{
    classifierState.active = true;
    classifierState.hasPreviousValues = false;
    classifierState.windowActive = false;
    classifierState.sessionStartTime = startTime;
    classifierState.windowStartTime = 0;
    classifierState.unstableGapStartTime = 0;
    classifierState.previousLitterBoxState = InitialWeight;
    classifierState.qualifyingWindows.count = 0;
    resetAccumulator(classifierState.entireSession);
    resetAccumulator(classifierState.currentWindow);
}

void updateSessionClassificationState(
    LitterBoxState litterBoxState,
    UnixTimeMs stateChangeTime
)
{
    if (!classifierState.active)
    {
        return;
    }

    LitterBoxState previousState = classifierState.previousLitterBoxState;

    if (litterBoxState == SoftStableWeight)
    {
        if (previousState == UnstableWeight && classifierState.windowActive)
        {
            UnixTimeMs unstableDuration =
                stateChangeTime - classifierState.unstableGapStartTime;
            if (unstableDuration >= UNSTABLE_GAP_JOIN_THRESHOLD_MS)
            {
                finishWindow(classifierState.unstableGapStartTime);
                startWindow(stateChangeTime);
            }
        }
        else if (!classifierState.windowActive)
        {
            startWindow(stateChangeTime);
        }
    }
    else if (
        litterBoxState == UnstableWeight &&
        previousState == SoftStableWeight &&
        classifierState.windowActive
    )
    {
        classifierState.unstableGapStartTime = stateChangeTime;
    }
    else if (litterBoxState == StableWeight && classifierState.windowActive)
    {
        UnixTimeMs windowEndTime = previousState == UnstableWeight
            ? classifierState.unstableGapStartTime
            : stateChangeTime;
        finishWindow(windowEndTime);
    }

    classifierState.previousLitterBoxState = litterBoxState;
}

void addSessionClassificationSample(
    const long sensorValues[SENSOR_AMOUNT],
    LitterBoxState litterBoxState
)
{
    if (!classifierState.active)
    {
        return;
    }

    if (classifierState.hasPreviousValues && litterBoxState == SoftStableWeight)
    {
        long movement = 0;

        for (int i = 0; i < SENSOR_AMOUNT; i++)
        {
            long difference = sensorValues[i] - classifierState.previousSensorValues[i];
            if (difference < 0)
            {
                difference = -difference;
            }

            if (difference > SENSOR_MOVEMENT_NOISE_FLOOR)
            {
                movement += difference - SENSOR_MOVEMENT_NOISE_FLOOR;
            }
        }

        addMovementSample(classifierState.entireSession, movement);
        if (classifierState.windowActive)
        {
            addMovementSample(classifierState.currentWindow, movement);
        }
    }

    for (int i = 0; i < SENSOR_AMOUNT; i++)
    {
        classifierState.previousSensorValues[i] = sensorValues[i];
    }
    classifierState.hasPreviousValues = true;
}

SessionClassificationResults finishSessionClassification(UnixTimeMs endTime)
{
    if (classifierState.windowActive)
    {
        UnixTimeMs windowEndTime =
            classifierState.previousLitterBoxState == UnstableWeight
                ? classifierState.unstableGapStartTime
                : endTime;
        finishWindow(windowEndTime);
    }

    SessionClassificationResults results = classifierState.qualifyingWindows;
    if (results.count == 0)
    {
        results.visits[0] = classifyAccumulator(
            classifierState.entireSession,
            classifierState.sessionStartTime,
            endTime
        );
        results.count = 1;
    }

    // Divide the full presence interval among the detected visits. The
    // soft-stable windows still determine each visit's classification.
    UnixTimeMs visitStartTime = classifierState.sessionStartTime;
    UnixTimeMs duration = endTime - visitStartTime;
    for (unsigned int i = 0; i < results.count; i++)
    {
        UnixTimeMs visitEndTime = classifierState.sessionStartTime +
            duration * (i + 1) / results.count;
        results.visits[i].startTime = visitStartTime;
        results.visits[i].endTime = visitEndTime;
        visitStartTime = visitEndTime;
    }

    cancelSessionClassification();
    return results;
}

void cancelSessionClassification()
{
    classifierState.active = false;
    classifierState.hasPreviousValues = false;
    classifierState.windowActive = false;
    classifierState.sessionStartTime = 0;
    classifierState.windowStartTime = 0;
    classifierState.unstableGapStartTime = 0;
    classifierState.previousLitterBoxState = InitialWeight;
    classifierState.qualifyingWindows.count = 0;
    resetAccumulator(classifierState.entireSession);
    resetAccumulator(classifierState.currentWindow);
}
