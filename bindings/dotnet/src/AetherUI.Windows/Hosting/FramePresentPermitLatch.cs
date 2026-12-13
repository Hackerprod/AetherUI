namespace AetherUI.Windows.Hosting;

/// <summary>One-shot backend side of the presentation gate. It is updated only on the renderer owner thread.</summary>
internal sealed class FramePresentPermitLatch(bool required)
{
    private long _swapChainGeneration;
    private FramePacingStateMachine.Ticket? _permit;
    internal bool IsPending => _permit is not null;
    internal bool IsAuthorizedFor(FramePacingStateMachine.Ticket ticket) => _permit == ticket;

    internal void SetSwapChainGeneration(long generation)
    {
        if (generation < _swapChainGeneration)
            throw new InvalidOperationException("Swap-chain generations must increase monotonically.");
        _swapChainGeneration = generation;
        _permit = null;
    }

    internal void Authorize(FramePacingStateMachine.Ticket ticket)
    {
        if (!required) throw new InvalidOperationException("Frame pacing is not enabled for this renderer.");
        if (ticket.WindowGeneration <= 0 || ticket.WaitToken <= 0 || ticket.SwapChainGeneration != _swapChainGeneration)
            throw new InvalidOperationException("The frame permit is stale or incomplete.");
        if (_permit is not null) throw new InvalidOperationException("A frame permit is already outstanding.");
        _permit = ticket;
    }

    internal void Cancel() => _permit = null;

    internal void Consume()
    {
        if (!required) return;
        if (_permit is not { } permit || permit.SwapChainGeneration != _swapChainGeneration)
            throw new InvalidOperationException("Present requires a fresh DXGI frame permit.");
        _permit = null;
    }
}
