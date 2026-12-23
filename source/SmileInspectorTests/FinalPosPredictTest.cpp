#include "DataModelUtils/ml/FinalPosAiModels.h"
#include "DataModelUtils/ml/FinalPosPredictionUtils.h"

#include "MRMesh/MRSerializer.h"

#include <gtest/gtest.h>

#include <string>

// Answers of AI Final Position services read without network: output.json of job, list of models

namespace
{

Json::Value sJson( const std::string& text )
{
    auto parsed = MR::deserializeJsonValue( text );
    EXPECT_TRUE( parsed.has_value() ) << text;
    return parsed ? *parsed : Json::Value{};
}

// Response as MR::WebRequest gives it
Json::Value sResponse( const int code, const std::string& text )
{
    Json::Value response( Json::objectValue );
    response["code"] = code;
    response["text"] = text;
    return response;
}

constexpr const char* JOB_OUTPUT = R"({
    "model_id": "pnpp-v15",
    "adapter": "default",
    "output_rotation_mode": "matrix",
    "teeth": {
        "08": { "XF": { "A": { "rowX": { "x": 1, "y": 0, "z": 0 }, "rowY": { "x": 0, "y": 1, "z": 0 },
                               "rowZ": { "x": 0, "y": 0, "z": 1 } },
                        "b": { "x": 0.5, "y": 0, "z": 0 } } }
    }
})";

constexpr const char* MODELS = R"({ "models": [
    { "id": "a", "model_id": "old-a", "name": "Model A", "default": true },
    { "id": "b", "name": "Model B", "deprecated": true },
    { "model_id": "old-c", "name": "Model C" }
] })";

} // namespace

TEST( FinalPosPredict, JobOutputIsAnswerOfModel )
{
    const Json::Value output = sJson( JOB_OUTPUT );
    std::string error;
    const auto validated = FinalPosPredictionUtils::validatePredictResult( output, error );
    ASSERT_TRUE( validated.has_value() ) << error;
    EXPECT_EQ( validated->rotationMode, "matrix" );
    ASSERT_NE( validated->teethNode, nullptr );
    EXPECT_TRUE( validated->teethNode->isMember( "08" ) );

    const auto xf = FinalPosPredictionUtils::parseMatrixXf( ( *validated->teethNode )["08"], "08" );
    ASSERT_TRUE( xf.has_value() ) << xf.error();
    EXPECT_FLOAT_EQ( xf->b.x, 0.5f );
}

TEST( FinalPosPredict, JobOutputWithoutTeethOrModeIsRefused )
{
    std::string error;
    Json::Value output = sJson( JOB_OUTPUT );
    output.removeMember( "teeth" );
    EXPECT_FALSE( FinalPosPredictionUtils::validatePredictResult( output, error ).has_value() );
    EXPECT_FALSE( error.empty() );

    output = sJson( JOB_OUTPUT );
    output["output_rotation_mode"] = "euler";
    error.clear();
    EXPECT_FALSE( FinalPosPredictionUtils::validatePredictResult( output, error ).has_value() );
    EXPECT_NE( error.find( "euler" ), std::string::npos );

    error.clear();
    EXPECT_FALSE( FinalPosPredictionUtils::validatePredictResult( Json::Value( "text" ), error ).has_value() );
}

TEST( FinalPosPredict, WorkflowJobsModelsAreNamedById )
{
    const auto models =
        FinalPosAiModels::parseModels( sResponse( 200, MODELS ), WebServices::FinalPosApiType::workflowJobs );
    ASSERT_TRUE( models.has_value() ) << models.error();
    ASSERT_EQ( models->size(), 2u );
    EXPECT_EQ( ( *models )[0].modelId, "a" );
    EXPECT_EQ( ( *models )[0].name, "Model A" );
    EXPECT_TRUE( ( *models )[0].isDefault );
    EXPECT_EQ( ( *models )[1].modelId, "b" );
    EXPECT_TRUE( ( *models )[1].deprecated );
}

TEST( FinalPosPredict, JobsModelsAreNamedByModelId )
{
    const auto models = FinalPosAiModels::parseModels( sResponse( 200, MODELS ), WebServices::FinalPosApiType::jobs );
    ASSERT_TRUE( models.has_value() ) << models.error();
    ASSERT_EQ( models->size(), 2u );
    EXPECT_EQ( ( *models )[0].modelId, "old-a" );
    EXPECT_EQ( ( *models )[1].modelId, "old-c" );
}

TEST( FinalPosPredict, ModelsListErrorsAreReported )
{
    EXPECT_FALSE(
        FinalPosAiModels::parseModels(
            sResponse( 200, R"({ "items": [] })" ), WebServices::FinalPosApiType::workflowJobs )
            .has_value() );
    EXPECT_FALSE(
        FinalPosAiModels::parseModels(
            sResponse( 500, R"({ "message": "down" })" ), WebServices::FinalPosApiType::workflowJobs )
            .has_value() );
}
