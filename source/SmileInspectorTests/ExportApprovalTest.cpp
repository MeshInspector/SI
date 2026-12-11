#include "DataModelUtils/ExportApproval.h"

#include <gtest/gtest.h>

TEST( SmileInspectorTests_ExportApproval, FeatureOffAllowsAny )
{
    const auto d = ExportApproval::decide( false, DataModel::RevisionStatus::None, false );
    EXPECT_TRUE( d.allowed );
    EXPECT_EQ( d.cause, ExportApproval::Cause::FeatureOff );
}

TEST( SmileInspectorTests_ExportApproval, ApprovedAllows )
{
    const auto d = ExportApproval::decide( true, DataModel::RevisionStatus::Approved, false );
    EXPECT_TRUE( d.allowed );
    EXPECT_EQ( d.cause, ExportApproval::Cause::Approved );
}

TEST( SmileInspectorTests_ExportApproval, UnlockPermissionAllowsNone )
{
    const auto d = ExportApproval::decide( true, DataModel::RevisionStatus::None, true );
    EXPECT_TRUE( d.allowed );
    EXPECT_EQ( d.cause, ExportApproval::Cause::UnlockPermission );
}

TEST( SmileInspectorTests_ExportApproval, NoneIsBlocked )
{
    const auto d = ExportApproval::decide( true, DataModel::RevisionStatus::None, false );
    EXPECT_FALSE( d.allowed );
    EXPECT_EQ( d.cause, ExportApproval::Cause::NotApproved );
}

TEST( SmileInspectorTests_ExportApproval, RejectedIsBlocked )
{
    const auto d = ExportApproval::decide( true, DataModel::RevisionStatus::Rejected, false );
    EXPECT_FALSE( d.allowed );
    EXPECT_EQ( d.cause, ExportApproval::Cause::NotApproved );
}
