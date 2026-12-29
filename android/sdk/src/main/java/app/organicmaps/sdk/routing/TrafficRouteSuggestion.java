package app.organicmaps.sdk.routing;

import androidx.annotation.NonNull;

/** What the user needs to choose between the followed route and a faster one. */
public final class TrafficRouteSuggestion
{
  /** Meaningless if {@link #isCurrentRouteBlocked}. */
  public final int savingSeconds;
  /** Time to the destination by the new route. */
  public final int newEtaSeconds;
  /** Formatted difference in length, empty if negligible. */
  @NonNull
  public final String distanceDifference;
  public final boolean isLonger;
  /** May be empty. */
  @NonNull
  public final String viaRoad;
  public final boolean isCurrentRouteBlocked;

  TrafficRouteSuggestion(int savingSeconds, int newEtaSeconds, @NonNull String distanceDifference, boolean isLonger,
                         @NonNull String viaRoad, boolean isCurrentRouteBlocked)
  {
    this.savingSeconds = savingSeconds;
    this.newEtaSeconds = newEtaSeconds;
    this.distanceDifference = distanceDifference;
    this.isLonger = isLonger;
    this.viaRoad = viaRoad;
    this.isCurrentRouteBlocked = isCurrentRouteBlocked;
  }
}
